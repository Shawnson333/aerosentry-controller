package io.aerosentry

import android.app.Application
import android.content.Intent
import android.net.Uri
import androidx.core.content.edit
import android.os.SystemClock
import android.provider.OpenableColumns
import androidx.compose.runtime.*
import androidx.core.content.FileProvider
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import androidx.room.Room
import kotlinx.coroutines.*
import kotlinx.coroutines.flow.*
import java.io.File
import java.util.UUID

internal suspend fun Bridge.readUpdate(version: Long?): Snapshot {
    if (version == null) return status(null)
    return try {
        status(version)
    } catch (_: java.io.IOException) {
        // Only a failed long poll gets one fresh snapshot. Bound the rate if it keeps failing.
        delay(1000)
        status(null)
    }
}

class Demo(active: Boolean = false) : Bridge {
    var current = Snapshot(1, true, "Idle", false, true, true, false, false,
        9.1, 30.2, 70.8, 39.9, false, false, false, false, "", "Synthetic readings",
        ambientC = 21.0, ambientRh = 46.2).let {
        if (active) it.copy(mode = "Manual dryer", running = true, armed = false,
            engine = true, energized = true, pump = true, valve = true) else it
    }
        private set
    override suspend fun status(since: Long?): Snapshot {
        if (since != null) delay(3000)
        return current
    }
    override suspend fun send(action: Action, choices: Choices): String {
        current = when (action) {
            Action.Stop -> current.copy(mode = "Idle", running = false, armed = true, pump = false, valve = false)
            Action.Heat -> current.copy(engine = true, energized = true)
            Action.Off -> current.copy(engine = false, energized = false)
            else -> current.copy(mode = action.label, running = true, armed = false, pump = true, valve = true)
        }
        return "Simulated • ${action.label}"
    }
}

class Controls {
    var pending by mutableStateOf(setOf<Action>())
        private set
    var replies by mutableStateOf(mapOf<Action, String>())
        private set
    var notice by mutableStateOf("")
    var revision by mutableIntStateOf(0)
        private set

    fun available(action: Action, status: Snapshot?, age: Long) =
        when {
            action.start -> pending.isEmpty() && status?.permits(action, age) == true
            action in pending -> false
            // Keep both stop paths open until a fresh snapshot confirms inactivity.
            pending.any { it.start } || status?.linked != true || age !in 0..24 -> true
            action == Action.Stop -> status.running != false
            else -> status.engine != false || status.energized != false
        }

    suspend fun issue(bridge: Bridge, action: Action, choices: Choices, status: Snapshot?, age: Long) {
        if (!available(action, status, age)) return
        pending += action
        revision++
        replies -= action
        try {
            val result = try {
                bridge.send(action, choices)
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                UNKNOWN
            }
            replies += action to result
            notice = "${action.label} • $result"
        } finally {
            pending -= action
        }
    }
}

class Console(private val app: Application) : AndroidViewModel(app), ConsoleUi {
    private val prefs = app.getSharedPreferences("console", 0)
    override var address by mutableStateOf(prefs.getString("address", "") ?: "")
    override var device by mutableStateOf(prefs.getString("unit", "Hangar 1") ?: "Hangar 1")
        private set
    override var choices by mutableStateOf(Choices(prefs.getInt("on", 3), prefs.getInt("off", 1), prefs.getInt("target", 20)))
    override var bridge by mutableStateOf<Bridge?>(null)
        private set
    override var activeAddress by mutableStateOf("")
    override var status by mutableStateOf<Snapshot?>(null)
    override var error by mutableStateOf("")
    override var setupError by mutableStateOf("")
    override var received by mutableLongStateOf(0L)
    override var controls by mutableStateOf(Controls())
    private var poll: Job? = null
    private var visible = false
    override val demo get() = bridge is Demo
    override val age get() = (SystemClock.elapsedRealtime() - received) / 1000

    override fun connect(sample: Boolean): Boolean {
        if (busy || controls.pending.isNotEmpty()) return false
        val next = if (sample) Demo() else try {
            HttpBridge(origin(address))
        } catch (_: IllegalArgumentException) {
            setupError = "Use a private HTTPS origin or this build’s approved HTTP host. Omit paths and credentials."
            return false
        }
        setupError = ""
        if (!sample) prefs.edit { putString("address", address.trim()) }
        activeAddress = if (sample) "Offline demo" else address.trim()
        bridge = next
        controls = Controls()
        archiveFiles = emptyList()
        message = ""
        received = 0
        refresh()
        return true
    }

    override fun foreground(value: Boolean) {
        visible = value
        refresh()
    }

    private fun refresh() {
        poll?.cancel()
        status = null
        error = ""
        val connection = bridge ?: return
        if (!visible) return
        poll = viewModelScope.launch {
            var version: Long? = null
            while (isActive) {
                try {
                    val next = connection.readUpdate(version)
                    ensureActive()
                    version = next.version
                    received = SystemClock.elapsedRealtime()
                    status = next
                    error = ""
                    delay(300)
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    version = null
                    status = null
                    error = if (e is java.io.IOException) "Cannot reach bridge • retrying in 4 seconds"
                        else "Invalid bridge response • check URL and service"
                    delay(4000)
                }
            }
        }
    }

    override fun command(action: Action) {
        val connection = bridge ?: return
        if (!visible || !controls.available(action, status, age)) return
        prefs.edit {
            putInt("on", choices.minutes)
            putInt("off", choices.hours)
            putInt("target", choices.rh)
        }
        viewModelScope.launch(start = CoroutineStart.UNDISPATCHED) {
            controls.issue(connection, action, choices, status, age)
            refresh()
        }
    }

    private val db = Room.databaseBuilder(app, Library::class.java, "history.db").build()
    override val files = db.records().files().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())
    override fun rows(unit: String) = db.records().rows(unit)
    override var busy by mutableStateOf(false)
    override var message by mutableStateOf("")
    override var archiveFiles by mutableStateOf(listOf<RemoteFile>())
    var saving: ByteArray? = null
    override var sharing by mutableStateOf<Intent?>(null)

    override fun select(unit: String) {
        if (busy || unit.isBlank()) return
        device = unit.trim()
        prefs.edit { putString("unit", device) }
    }

    private fun work(block: suspend () -> String) {
        if (busy) return
        busy = true
        message = ""
        viewModelScope.launch {
            try {
                message = withContext(Dispatchers.IO) { block() }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                message = "Could not complete request. Check file, access and connection. CSV limit 16 MiB."
            } finally {
                busy = false
            }
        }
    }

    override fun load(uri: Uri) = work {
        val resolver = app.contentResolver
        val name = resolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
            ?.use { if (it.moveToFirst()) it.getString(0) else null } ?: "import.csv"
        val data = checkNotNull(resolver.openInputStream(uri)).use { stream ->
            val out = java.io.ByteArrayOutputStream()
            val buffer = ByteArray(8192)
            while (true) {
                val n = stream.read(buffer)
                if (n < 0) break
                require(out.size() + n <= LIMIT)
                out.write(buffer, 0, n)
            }
            out.toByteArray()
        }
        db.import(device, "SD import • $name", data)
    }

    override fun archive(file: RemoteFile?) {
        val live = bridge as? HttpBridge ?: return
        work {
            val api = Archive { live.fetch(it, limit = LIMIT) }
            if (file != null) {
                val bytes = api.download(file)
                if (bytes != null) return@work db.import(device, "Archive • ${file.name} • ${file.revision}", bytes)
            }
            val index = api.index()
            withContext(Dispatchers.Main) { archiveFiles = index.orEmpty() }
            when {
                index == null -> "Archive unavailable • import copied CSVs"
                file != null -> "Revision changed • select again from refreshed list"
                else -> "${index.size} archive files"
            }
        }
    }

    override fun erase() = work {
        db.erase(device)
        File(app.cacheDir, "exports").deleteRecursively()
        "Deleted history for $device and temporary shares"
    }

    override fun prepare(source: Source?, rows: List<Entry>, events: Boolean, share: Boolean, create: () -> Unit) = work {
        val bytes = if (source == null) export(rows, events) else {
            java.io.ByteArrayOutputStream().apply {
                db.records().original(source.id).forEach { write(it) }
            }.toByteArray().also { require(it.isNotEmpty()) }
        }
        if (share) {
            val dir = File(app.cacheDir, "exports").apply { mkdirs() }
            dir.listFiles()?.filter { System.currentTimeMillis() - it.lastModified() > 86400000 }?.forEach { it.delete() }
            val file = File(dir, "AeroSentry-${UUID.randomUUID()}.csv").apply { writeBytes(bytes) }
            val uri = FileProvider.getUriForFile(app, "io.aerosentry.csv", file)
            withContext(Dispatchers.Main) { sharing = shareCsv(uri) }
        } else withContext(Dispatchers.Main) {
            saving = bytes
            create()
        }
        ""
    }

    override fun save(uri: Uri?) {
        val bytes = saving
        saving = null
        if (uri == null) return
        work {
            requireNotNull(bytes)
            checkNotNull(app.contentResolver.openOutputStream(uri, "wt")).use { it.write(bytes) }
            "Saved CSV"
        }
    }
}

fun shareCsv(uri: Uri) = Intent(Intent.ACTION_SEND).apply {
    type = "text/csv"
    putExtra(Intent.EXTRA_STREAM, uri)
    addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
}
