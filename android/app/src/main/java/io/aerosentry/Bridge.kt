package io.aerosentry

import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.serialization.json.*
import okhttp3.*
import okhttp3.HttpUrl.Companion.toHttpUrl
import okhttp3.MediaType.Companion.toMediaType
import okio.BufferedSink
import java.io.IOException
import java.util.concurrent.TimeUnit
import kotlin.coroutines.resume
import kotlin.coroutines.resumeWithException

enum class Action(val wire: String, val label: String, val settings: Boolean = false) {
    Purge("purge", "Purge", true),
    Manual("manual", "Manual dryer", true),
    Auto("auto", "Automatic dryer", true),
    Heat("heaton", "Engine Heat"),
    Stop("stop", "Stop cycle"),
    Off("heatoff", "Heat off");

    val start get() = this != Stop && this != Off
}

data class Choices(val minutes: Int = 3, val hours: Int = 1, val rh: Int = 20) {
    init {
        require(minutes in 1..5 && hours in 1..3 && rh in listOf(15, 20, 25, 30))
    }

    fun body(action: Action) = buildJsonObject {
        put("command", action.wire)
        if (action.settings) {
            put("dryerOnMinutes", minutes)
            put("dryerOffHours", hours)
            put("dryerTargetRH", rh)
        }
    }.toString()
}

private fun JsonObject.flag(key: String) = when (this[key]) {
    JsonPrimitive(true) -> true
    JsonPrimitive(false) -> false
    else -> null
}

private fun JsonObject.string(key: String) =
    this[key]?.jsonPrimitive?.takeIf { it.isString }?.content

data class Snapshot(
    val version: Long, val linked: Boolean, val mode: String, val running: Boolean?,
    val ready: Boolean?, val armed: Boolean?, val engine: Boolean?, val energized: Boolean?,
    val to: Double?, val from: Double?, val chamber: Double?, val chip: Double?,
    val pump: Boolean?, val heater: Boolean?, val fan: Boolean?, val valve: Boolean?,
    val note: String, val shared: String,
    val ambientC: Double? = null, val ambientRh: Double? = null,
    val toAtAmbient: Double? = null, val fromAtAmbient: Double? = null
) {
    fun permits(action: Action, age: Long): Boolean {
        if (!action.start) return true
        if (!linked || age !in 0..24 || ready != true) return false
        return if (action.settings) running == false && mode.equals("idle", true)
        else engine == false && energized == false && !mode.contains("recharge", true)
    }
}

fun parseStatus(body: String): Snapshot = with(Json.parseToJsonElement(body).jsonObject) {
    fun reading(name: String, valid: String? = null): Double? {
        if (valid != null && flag(valid) != true) return null
        return get(name)?.jsonPrimitive?.takeUnless { it.isString }?.doubleOrNull
            ?.takeIf { it.isFinite() && (!name.endsWith("Rh") || it in 0.0..100.0) }
    }
    val ambientC = reading("ambientC", "ambientValid")
    fun corrected(side: String): Double? {
        if (ambientC == null || reading(side + "Rh", side + "Valid") == null) return null
        return reading(side + "AtAmbient")?.takeIf { it in 0.0..100.01 }
    }
    Snapshot(
        getValue("version").jsonPrimitive.let { require(!it.isString); it.long.also { n -> require(n >= 0) } },
        requireNotNull(flag("connected")) && flag("radio") == true,
        requireNotNull(string("mode")?.takeIf { it.isNotBlank() }), flag("running"),
        flag("relays"), flag("autoRecharge"), flag("engineHeat"), flag("engineHeatOn"),
        reading("toRh", "toValid"), reading("fromRh", "fromValid"),
        reading("chamberF", "chamberValid"), reading("chipC"),
        flag("pump"), flag("heat"), flag("fan"), flag("valve"),
        string("linkNote").orEmpty(), string("lastReply").orEmpty(),
        ambientC, reading("ambientRh", "ambientValid"), corrected("to"), corrected("from")
    )
}

const val UNKNOWN = "Outcome unknown. Check at the machine before acting again."
fun reply(body: String): String = with(Json.parseToJsonElement(body).jsonObject) {
    val reason = string("text").orEmpty()
    when {
        flag("ok") != true || flag("accepted") == null -> "$UNKNOWN $reason"
        flag("accepted") == false -> "Refused • $reason Check at the machine."
        else -> "Accepted • $reason"
    }
}

fun origin(input: String, httpHost: String = BuildConfig.HTTP_HOST): HttpUrl {
    val url = input.trim().toHttpUrl()
    require(url.encodedPath == "/" && url.query == null && url.fragment == null &&
        url.username.isEmpty() && url.password.isEmpty())
    val ip = url.host.split('.').mapNotNull(String::toIntOrNull)
    val privateIp = ip.size == 4 && ip.joinToString(".") == url.host && ip.all { it in 0..255 } &&
        (ip[0] == 10 || ip[0] == 172 && ip[1] in 16..31 || ip[0] == 192 && ip[1] == 168 ||
            ip[0] == 100 && ip[1] in 64..127)
    require(privateIp && (url.isHttps || url.host == httpHost) ||
        url.isHttps && url.host.endsWith(".ts.net"))
    return url
}

interface Bridge {
    suspend fun status(since: Long?): Snapshot
    suspend fun send(action: Action, choices: Choices): String
}

// Also prevent HTTP follow-ups (e.g. a 503 with Retry-After: 0).
class SinglePost(private val json: String) : RequestBody() {
    override fun contentType() = "application/json".toMediaType()
    override fun contentLength() = json.toByteArray().size.toLong()
    override fun isOneShot() = true
    override fun writeTo(sink: BufferedSink) { sink.writeUtf8(json) }
}

private val client by lazy {
    OkHttpClient.Builder().followRedirects(false).followSslRedirects(false)
        .retryOnConnectionFailure(false).connectTimeout(5, TimeUnit.SECONDS)
        .readTimeout(35, TimeUnit.SECONDS).build()
}

const val LIMIT = 16 * 1024 * 1024
data class Payload(val code: Int, val bytes: ByteArray, val mime: String) {
    fun json(): String {
        require(code == 200)
        return bytes.decodeToString()
    }
}

class HttpBridge(private val base: HttpUrl) : Bridge {
    suspend fun fetch(path: String, post: String? = null, limit: Int = 65536): Payload =
        suspendCancellableCoroutine { continuation ->
            val request = Request.Builder().url(requireNotNull(base.resolve(path)))
                .header("Cache-Control", "no-store")
            // The Python bridge closes HTTP/1.0 sockets after each response.
            if (!base.isHttps) request.header("Connection", "close")
            if (post != null) request.post(SinglePost(post))
            val call = client.newCall(request.build())
            call.timeout().timeout(if (post != null) 18 else 40, TimeUnit.SECONDS)
            continuation.invokeOnCancellation { call.cancel() }
            call.enqueue(object : Callback {
                override fun onFailure(call: Call, e: IOException) = continuation.resumeWithException(e)
                override fun onResponse(call: Call, response: Response) {
                    continuation.resumeWith(runCatching {
                        response.use {
                            val body = checkNotNull(it.body)
                            require(body.contentLength() <= limit)
                            val source = body.source()
                            require(!source.request(limit.toLong() + 1))
                            Payload(it.code, source.readByteArray(), it.header("Content-Type").orEmpty().substringBefore(';'))
                        }
                    })
                }
            })
        }

    override suspend fun status(since: Long?) = parseStatus(
        fetch("/api/status" + (since?.let { "?since=$it" } ?: "")).json()
    )
    override suspend fun send(action: Action, choices: Choices) =
        reply(fetch("/api/command", choices.body(action)).json())
}
