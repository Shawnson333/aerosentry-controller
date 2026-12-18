package io.aerosentry

import androidx.room.*
import kotlinx.coroutines.flow.Flow
import kotlinx.serialization.json.*
import okhttp3.HttpUrl.Companion.toHttpUrl
import org.apache.commons.csv.CSVFormat

import java.security.MessageDigest
import java.time.LocalDateTime
import java.time.ZoneOffset


const val READINGS = "date,time,epoch,mode,to_rh,to_c,from_rh,from_c,amb_rh,amb_c,chamber_f,vent_pa,pump,heater,fan,valve,engine_heat,engine_heat_out"
const val EVENTS = "date,time,text"

@Entity(primaryKeys = ["device", "line"])
data class Entry(val device: String, val line: String, val stamp: Long, val mode: String, val epoch: Long?) {
    val time get() = line.take(19).replace(',', ' ')
    val event get() = epoch == null
    @delegate:Ignore val values by lazy { line.split(',') }
    fun value(column: Int, fahrenheit: Boolean): Double? {
        val v = values[column].toDoubleOrNull() ?: return null
        return when {
            column == 10 && !fahrenheit -> (v - 32) / 1.8
            column in listOf(5, 7, 9) && fahrenheit -> v * 1.8 + 32
            else -> v
        }
    }
}

@Entity
data class Source(@PrimaryKey val id: String, val device: String, val name: String, val note: String)
@Entity(primaryKeys = ["source", "part"])
data class Chunk(val source: String, val part: Int, val data: ByteArray)

@Dao
interface Records {
    @Insert(onConflict = OnConflictStrategy.IGNORE)
    suspend fun insert(rows: List<Entry>): List<Long>
    @Insert(onConflict = OnConflictStrategy.IGNORE)
    suspend fun save(file: Source)
    @Insert(onConflict = OnConflictStrategy.IGNORE)
    suspend fun store(chunk: Chunk)
    @Query("SELECT * FROM Source ORDER BY rowid DESC")
    fun files(): Flow<List<Source>>
    @Query("SELECT * FROM Entry WHERE device=:device ORDER BY stamp, rowid")
    fun rows(device: String): Flow<List<Entry>>
    @Query("SELECT data FROM Chunk WHERE source=:id ORDER BY part")
    suspend fun original(id: String): List<ByteArray>
    @Query("DELETE FROM Entry WHERE device=:device")
    suspend fun deleteRows(device: String)
    @Query("DELETE FROM Chunk WHERE source IN (SELECT id FROM Source WHERE device=:device)")
    suspend fun deleteChunks(device: String)
    @Query("DELETE FROM Source WHERE device=:device")
    suspend fun deleteSources(device: String)
}

@Database(entities = [Entry::class, Source::class, Chunk::class], version = 1, exportSchema = false)
abstract class Library : RoomDatabase() {
    abstract fun records(): Records

    suspend fun import(device: String, name: String, bytes: ByteArray): String {
        val parsed = parseCsv(device, bytes)
        val id = MessageDigest.getInstance("SHA-256").run {
            update("$device\u0000$name\u0000".toByteArray())
            digest(bytes).joinToString("") { "%02x".format(it) }
        }
        return withTransaction {
            val dao = records()
            val added = dao.insert(parsed.rows).count { it != -1L }
            dao.save(Source(id, device, name, parsed.note))
            for (start in bytes.indices step 262144) {
                dao.store(Chunk(id, start, bytes.copyOfRange(start, minOf(start + 262144, bytes.size))))
            }
            "$added new records • ${parsed.note}"
        }
    }

    suspend fun erase(device: String) = withTransaction {
        records().deleteChunks(device)
        records().deleteRows(device)
        records().deleteSources(device)
    }
}

data class Parsed(val rows: List<Entry>, val note: String)

fun parseCsv(device: String, bytes: ByteArray): Parsed {
    require(bytes.size in 1..LIMIT)
    val text = bytes.decodeToString().removePrefix("\uFEFF")
    val header = text.substringBefore('\n').trimEnd('\r')
    require(header == READINGS || header == EVENTS)
    val events = header == EVENTS
    val warnings = linkedSetOf<String>()
    val rows = mutableListOf<Entry>()
    val times = hashSetOf<Long>()
    val complete = if (text.endsWith('\n')) text else {
        warnings.add("Incomplete tail held back")
        text.substringBeforeLast('\n', "")
    }
    CSVFormat.DEFAULT.parse(complete.reader()).use { csv ->
        val iterator = csv.iterator()
        require(iterator.hasNext())
        iterator.next()
        while (true) {
            val fields = try {
                if (!iterator.hasNext()) break
                iterator.next().toList()
            } catch (_: java.io.UncheckedIOException) {
                warnings.add("Broken quoted row • check file")
                break
            }
            val row = runCatching {
                require(fields.size == if (events) 3 else 18)
                val clock = LocalDateTime.parse(fields[0] + "T" + fields[1])
                val stamp = clock.toEpochSecond(ZoneOffset.UTC) // wall-clock axis only
                if (clock.year == 1970) warnings.add("1970 clock")
                val epoch = if (events) null else fields[2].toLong()
                if (!events) {
                    require(fields[3].isNotBlank())
                    for (i in 4..11) require(fields[i].isEmpty() || fields[i].toDouble().isFinite())
                    for (i in 12..17) require(fields[i] == "0" || fields[i] == "1")
                }
                val last = rows.lastOrNull()
                if (last != null && (stamp < last.stamp || (epoch != null && epoch < last.epoch!!)))
                    warnings.add("Clock moved back")
                if (!times.add(stamp)) warnings.add("Repeated time")
                Entry(device, CSVFormat.DEFAULT.format(*fields.toTypedArray()), stamp,
                    if (events) "Event" else fields[3], epoch)
            }.getOrNull()
            if (row == null) warnings.add("Invalid row skipped") else rows.add(row)
        }
    }
    require(rows.isNotEmpty() || complete.trimEnd() == header)
    return Parsed(rows, warnings.joinToString(" • ").ifEmpty { "Complete" })
}

fun export(rows: List<Entry>, events: Boolean): ByteArray = buildString {
    appendLine(if (events) EVENTS else READINGS)
    rows.filter { it.event == events }.forEach { appendLine(it.line) }
}.toByteArray()

fun gap(a: Entry, b: Entry) = b.stamp - a.stamp !in 1L..(if (a.mode == "Idle") 90L else 20L) ||
    b.epoch!! - a.epoch!! != b.stamp - a.stamp

fun cycles(rows: List<Entry>): Map<String, LongRange> {
    val result = linkedMapOf<String, LongRange>()
    var last: Entry? = null
    var key = ""
    for (row in rows) {
        if (row.event) continue
        if (row.mode != "Idle") {
            if (last == null || last.mode != row.mode || gap(last, row))
                key = "${row.mode} • ${row.time}"
            result[key] = (result[key]?.first ?: row.stamp)..row.stamp
        }
        last = row
    }
    return result
}

data class RemoteFile(val id: String, val name: String, val kind: String, val bytes: Int, val revision: String)
class Archive(val get: suspend (String) -> Payload) {
    private val path = "/api/v1/history/files"
    suspend fun index(): List<RemoteFile>? {
        val response = get(path)
        if (response.code == 404) return null
        val json = Json.parseToJsonElement(response.json()).jsonObject
        require(json["schema"] == JsonPrimitive(1))
        return json.getValue("files").jsonArray.map { item ->
            fun field(key: String) = item.jsonObject.getValue(key).jsonPrimitive.content
            RemoteFile(field("id"), field("name"), field("kind"), field("bytes").toInt(), field("revision")).also {
                require(it.kind in listOf("readings", "events") && it.bytes in 1..LIMIT)
                require(it.id.isNotBlank() && it.id !in listOf(".", "..") && it.revision.isNotBlank())
                require(it.name.matches(Regex("[A-Za-z0-9_.-]+[.]csv")))
            }
        }
    }

    suspend fun download(file: RemoteFile): ByteArray? {
        val url = "https://archive.invalid$path".toHttpUrl().newBuilder()
            .addPathSegment(file.id).addQueryParameter("revision", file.revision).build()
        val data = get(url.encodedPath + "?" + url.encodedQuery)
        if (data.code == 409) return null
        require(data.code == 200 && data.mime == "text/csv" && data.bytes.size == file.bytes)
        val header = data.bytes.decodeToString().substringBefore('\n').trim()
        require(header == if (file.kind == "events") EVENTS else READINGS)
        return data.bytes
    }
}
