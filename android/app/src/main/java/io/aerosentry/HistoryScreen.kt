package io.aerosentry

import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import android.content.Intent
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.*
import androidx.compose.ui.platform.LocalContext
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import java.time.LocalDateTime
import java.time.ZoneOffset

private fun samples(): List<Entry> {
    val csv = buildString {
        appendLine(READINGS)
        repeat(60) { i ->
            val time = "2026-12-18,10:00:00".replace("00:00", "%02d:%02d".format(java.util.Locale.US, i / 6, i % 6 * 10))
            appendLine("$time,${1797588000 + i * 10},Purge,${9 + i / 8},21,${30 - i / 4},22,36,21,71,28,1,0,0,1,0,0")
        }
    }
    return parseCsv("Sample", csv.toByteArray()).rows
}

fun wall(text: String) = runCatching {
    LocalDateTime.parse(text.trim().replace(' ', 'T')).toEpochSecond(ZoneOffset.UTC)
}.getOrNull()

fun filtered(rows: List<Entry>, window: LongRange, mode: String, cycle: LongRange?) =
    rows.filter { it.stamp in window && (cycle == null || it.stamp in cycle) &&
        (it.event || mode == "All" || mode == it.mode) }

@Composable
fun HistoryScreen(vm: ConsoleUi) {
    val files by vm.files.collectAsStateWithLifecycle()
    val unit = vm.device
    val stored by remember(unit) { vm.rows(unit) }.collectAsStateWithLifecycle(emptyList())
    var sample by rememberSaveable(vm.demo, unit) { mutableStateOf(vm.demo) }
    val context = LocalContext.current
    val preview = androidx.compose.ui.platform.LocalInspectionMode.current
    val open = if (preview) null else rememberLauncherForActivityResult(OpenDocument()) { uri ->
        if (uri != null) { sample = false; vm.load(uri) }
    }
    val save = if (preview) null else rememberLauncherForActivityResult(CreateDocument("text/csv"), vm::save)
    LaunchedEffect(vm.sharing) {
        vm.sharing?.let {
            vm.sharing = null
            context.startActivity(Intent.createChooser(it, "Share selected CSV"))
        }
    }
    var edit by rememberSaveable(unit) { mutableStateOf(unit) }
    var erase by remember { mutableStateOf(false) }
    val sources = files.filter { it.device == unit }
    var chosen by rememberSaveable { mutableStateOf("") }
    val original = sources.firstOrNull { it.id == chosen }
    val data = if (sample) remember { samples() } else stored
    var view by rememberSaveable { mutableStateOf("Readings") }
    val modes = remember(data) { listOf("All") + data.filterNot { it.event }.map { it.mode }.distinct() }
    val inferred = remember(data) { cycles(data) }
    var period by rememberSaveable(unit, sample) { mutableStateOf("24 h") }
    var mode by rememberSaveable(unit, sample) { mutableStateOf("All") }
    var cycle by rememberSaveable(unit, sample) { mutableStateOf("All") }
    var start by rememberSaveable(data.size) { mutableStateOf(data.firstOrNull()?.time.orEmpty()) }
    var end by rememberSaveable(data.size) { mutableStateOf(data.lastOrNull()?.time.orEmpty()) }
    val latest = data.lastOrNull()?.stamp ?: 0L
    val window = when (period) {
        "Custom" -> (wall(start) ?: Long.MAX_VALUE)..(wall(end) ?: Long.MIN_VALUE)
        "All" -> Long.MIN_VALUE..Long.MAX_VALUE
        else -> (latest - when (period) { "1 h" -> 3600; "7 d" -> 604800; else -> 86400 })..latest
    }
    val visible = remember(data, window, cycle, mode) { filtered(data, window, mode, inferred[cycle]) }
    val events = view == "Events"
    val rows = remember(visible, view) { visible.filter { it.event == events } }
    var metric by rememberSaveable { mutableStateOf(metrics.first()) }
    var fahrenheit by rememberSaveable { mutableStateOf(true) }
    val column = 4 + metrics.indexOf(metric)
    val units = unitFor(column, fahrenheit)
    var manage by rememberSaveable { mutableStateOf(false) }
    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp)) {
        item {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text("History", Modifier.weight(1f), style = MaterialTheme.typography.headlineMedium)
                if (data.isNotEmpty()) TextButton({ manage = !manage }) {
                    Text(if (manage) "Close files" else "Files & import")
                }
            }
            Caption(if (sample) "SYNTHETIC SAMPLE" else "$unit · SD records · controller time")
            if (vm.busy) LinearProgressIndicator(Modifier.fillMaxWidth())
            if (vm.message.isNotEmpty()) Text(vm.message)
        }
        if (manage || data.isEmpty()) item {
            Panel("Local library") {
                if (files.isNotEmpty()) Pick("Device", unit, files.map { it.device }.distinct()) {
                    sample = false
                    vm.select(it)
                }
                OutlinedTextField(edit, { edit = it.take(60) }, label = { Text("Device name") })
                OutlinedButton({ vm.select(edit); sample = false }, enabled = !vm.busy && edit.isNotBlank()) {
                    Text("Use device")
                }
                Caption("Use a separate name for each machine.")
                Button({ open?.launch(arrayOf("*/*")) }, enabled = !vm.busy && edit.trim() == unit) {
                    Text("Import SD CSV • $unit")
                }
                TextButton({ sample = !sample }) { Text(if (sample) "Show SD records" else "Show synthetic sample") }
                if (vm.bridge is HttpBridge) {
                    OutlinedButton({ vm.archive() }, enabled = !vm.busy) { Text("Check read-only archive") }
                    vm.archiveFiles.forEach { file ->
                        TextButton({ vm.archive(file); sample = false }, enabled = !vm.busy) {
                            Text("Download ${file.name} • ${file.bytes} bytes")
                        }
                    }
                }
                if (sources.isNotEmpty()) {
                    val labels = sources.mapIndexed { i, f -> "${i + 1} • ${f.name}" }
                    Pick("Original", labels.getOrNull(sources.indexOf(original)) ?: "Select", labels) {
                        chosen = sources[labels.indexOf(it)].id
                    }
                    if (original != null) {
                        Caption(original.note)
                        ExportButtons(vm, original, emptyList(), false) { save?.launch("original.csv") }
                    }
                    TextButton({ erase = true }, enabled = !vm.busy) { Text("Delete device history") }
                }
            }
        }
        if (data.isNotEmpty()) {
            item {
                Surface(Modifier.fillMaxWidth(), shape = RoundedCornerShape(16.dp)) {
                    Column(Modifier.padding(horizontal = 16.dp, vertical = 6.dp)) {
                        val summary = listOfNotNull(view, period, mode.takeUnless { events || it == "All" },
                            cycle.takeUnless { it == "All" }).joinToString(" · ")
                        Disclosure("Filters", summary) {
                            Pick("Window", period, listOf("1 h", "24 h", "7 d", "All", "Custom")) { period = it }
                            if (period == "Custom") {
                                OutlinedTextField(start, { start = it }, label = { Text("From • YYYY-MM-DD HH:mm:ss") })
                                OutlinedTextField(end, { end = it }, label = { Text("To • YYYY-MM-DD HH:mm:ss") })
                                if (window.isEmpty()) Text("Check dates and order")
                            }
                            Pick("Mode", mode, modes) { mode = it }
                            Pick("Inferred cycle", cycle, listOf("All") + inferred.keys) { cycle = it }
                            Pick("Table", view, listOf("Readings", "Events")) { view = it }
                            if (events) Caption("Mode only filters readings.")
                        }
                    }
                }
            }
            if (!events) item {
                Panel("Trend") {
                    Pick("Signal", metric, metrics) { metric = it }
                    TextButton({ fahrenheit = !fahrenheit }) { Text(if (fahrenheit) "Switch to °C" else "Switch to °F") }
                    if (rows.isNotEmpty()) Chart(rows, visible.filter { it.event }, column, fahrenheit)
                }
            }
            item {
                Panel("${rows.size} ${view.lowercase()}") {
                    Caption("CSV includes the full filtered range in original units.")
                    if (rows.isNotEmpty()) ExportButtons(vm, null, rows, events) {
                        save?.launch("${if (sample) "sample" else "filtered"}-$view.csv")
                    }
                }
            }
            items(rows) { row ->
                if (events) Text(row.line) else {
                    Text("${row.time}   •   ${row.mode}")
                    Caption("$metric  ${row.value(column, fahrenheit).display(units)}   /   epoch ${row.epoch}")
                }
                HorizontalDivider()
            }
        }
    }
    if (erase) AlertDialog({ erase = false }, title = { Text("Delete $unit history?") },
        text = { Text("Removes imported records, saved originals and temporary shares. External files remain.") },
        confirmButton = { TextButton({ erase = false; vm.erase() }) { Text("Delete") } },
        dismissButton = { TextButton({ erase = false }) { Text("Cancel") } })
}

@Composable
private fun ExportButtons(vm: ConsoleUi, source: Source?, rows: List<Entry>, events: Boolean, create: () -> Unit) {
    Row {
        TextButton({ vm.prepare(source, rows, events, false, create) }, enabled = !vm.busy) { Text("Save CSV") }
        TextButton({ vm.prepare(source, rows, events, true, create) }, enabled = !vm.busy) { Text("Share CSV") }
    }
}
