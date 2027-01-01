package io.aerosentry

import kotlinx.coroutines.*
import org.junit.Assert.*
import org.junit.Test
import java.io.IOException

fun fixture(name: String) = checkNotNull(ContractTest::class.java.getResourceAsStream("/$name")).bufferedReader().use { it.readText() }

class ContractTest {
    private val raw = fixture("status.json")
    private val idle = parseStatus(raw)
    private val daily = fixture("2026-12-18.csv")
    private val events = fixture("events.csv")
    private fun parse(text: String) = parseCsv("unit", text.toByteArray())

    @Test fun failedLongPollRecoversOnceWithFreshSnapshot() = runBlocking {
        val requests = mutableListOf<Long?>()
        val fake = object : Bridge {
            override suspend fun status(since: Long?): Snapshot {
                requests.add(since)
                if (requests.size != 2) throw IOException("closed")
                return idle.copy(version = 1)
            }
            override suspend fun send(action: Action, choices: Choices): String = error("Unexpected POST")
        }
        assertEquals(1L, fake.readUpdate(42L).version)
        assertEquals(listOf(42L, null), requests)
        assertTrue(runCatching { fake.readUpdate(null) }.exceptionOrNull() is IOException)
        assertTrue(runCatching { fake.readUpdate(1L) }.exceptionOrNull() is IOException)
        assertEquals(listOf(42L, null, null, 1L, null), requests)
    }

    @Test fun ambientRequiresValidLiveReadings() {
        fun ambient(valid: Boolean, rh: Double) = parseStatus(
            raw.trimEnd().dropLast(1) + ""","ambientValid":$valid,"ambientC":21.0,"ambientRh":$rh}"""
        )
        assertNull(idle.ambientC)
        assertNull(idle.ambientRh)
        assertNull(ambient(false, 36.0).ambientC)
        assertNull(ambient(false, 36.0).ambientRh)
        assertNull(ambient(true, 101.0).ambientRh)
        assertEquals(36.0, ambient(true, 36.0).ambientRh)
        assertEquals(21.0, ambient(true, 36.0).ambientC)
    }

    @Test fun correctedRhRequiresLiveProbeAndAmbient() {
        val body = raw.trimEnd().dropLast(1) +
            ""","ambientValid":true,"ambientC":21.0,"ambientRh":50,"toAtAmbient":100.01,"fromAtAmbient":18.7}"""
        val sample = parseStatus(body)
        assertEquals(100.01, sample.toAtAmbient)
        assertEquals(18.7, sample.fromAtAmbient)
        assertEquals(9.1, sample.to)
        assertNull(idle.toAtAmbient)
        assertNull(parseStatus(body.replace("\"ambientValid\":true", "\"ambientValid\":false")).fromAtAmbient)
        assertNull(parseStatus(body.replace("\"toValid\": true", "\"toValid\": false")).toAtAmbient)
        assertNull(parseStatus(body.replace("100.01", "101")).toAtAmbient)
    }

    @Test fun independentStopsRequireConfirmedInactivityToDisable() {
        val controls = Controls()
        val off = idle.copy(linked = true, running = false, engine = false, energized = false)
        assertFalse(controls.available(Action.Stop, off, 0))
        assertFalse(controls.available(Action.Off, off, 0))
        assertTrue(controls.available(Action.Stop, off.copy(running = true), 0))
        assertTrue(controls.available(Action.Off, off.copy(engine = true), 0))
        assertTrue(controls.available(Action.Off, off.copy(energized = true), 0))
        for (action in listOf(Action.Stop, Action.Off)) {
            assertTrue(controls.available(action, null, 0))
            assertTrue(controls.available(action, off, 25))
            assertTrue(controls.available(action, off.copy(linked = false), 0))
        }
    }

    @Test fun sixBodiesAndLocalPreference() {
        assertEquals(true, idle.armed)
        assertEquals(listOf("purge","manual","auto","heaton","stop","heatoff"), Action.entries.map { it.wire })
        Action.entries.forEach { action ->
            val suffix = if (action.wire in listOf("purge","manual","auto"))
                ""","dryerOnMinutes":5,"dryerOffHours":3,"dryerTargetRH":30""" else ""
            val body = Choices(5, 3, 30).body(action)
            assertEquals("""{"command":"${action.wire}"$suffix}""", body)
            assertFalse(body.contains("recharge", true))
            assertTrue(SinglePost(body).isOneShot())
        }
        assertThrows(IllegalArgumentException::class.java) { Choices(6) }
        assertThrows(IllegalArgumentException::class.java) { Choices(1, 0) }
        assertThrows(IllegalArgumentException::class.java) { Choices(rh = 16) }
    }

    @Test fun endpointScope() {
        assertEquals(8080, origin("http://10.0.0.1:8080", "10.0.0.1").port)
        listOf("http://10.0.0.2", "https://example.com", "https://10.0.0.2/control", "https://user@10.0.0.2")
            .forEach { assertTrue(runCatching { origin(it, "10.0.0.1") }.isFailure) }
    }

    @Test fun malformedInvalidOrDisconnected() {
        assertTrue(runCatching { parseStatus("{}") }.isFailure)
        assertTrue(runCatching { parseStatus("bad") }.isFailure)
        assertNull(parseStatus(raw.replace("\"toValid\": true", "\"toValid\": false")).to)
        assertNull(parseStatus(raw.replace("30.2", "null")).from)
        assertFalse(idle.copy(linked = false).permits(Action.Manual, 0))
        assertFalse(idle.permits(Action.Auto, 25))
        assertTrue(idle.permits(Action.Stop, 60))
        assertEquals(0L, parseStatus(raw.replace("\"version\": 1", "\"version\": 0")).version)
    }

    @Test fun repliesBelongToPost() {
        val other = idle.copy(shared = "Start accepted")
        assertTrue(other.shared.contains("accepted"))
        assertTrue(reply("""{"ok":true,"accepted":false,"text":"Wet-bed lock"}""").contains("Wet-bed lock"))
        assertTrue(reply("""{"ok":false,"accepted":false}""").startsWith(UNKNOWN))
        assertTrue(reply("""{"ok":true}""").startsWith(UNKNOWN))
        assertTrue(reply("""{"ok":true,"accepted":true,"text":"OK"}""").startsWith("Accepted"))
    }

    @Test fun pendingStartAllowsBothStopsButNoReplay() = runBlocking {
        val calls = mutableListOf<Action>()
        val gate = CompletableDeferred<Unit>()
        val fake = object : Bridge {
            override suspend fun status(since: Long?) = idle.copy(shared = "Saturation stopped dryer")
            override suspend fun send(action: Action, choices: Choices): String {
                calls.add(action)
                if (action.start) { gate.await(); throw IOException() }
                return "Stopped"
            }
        }
        val controls = Controls()
        suspend fun issue(action: Action) = controls.issue(fake, action, Choices(), idle, 0)
        val pending = launch(start = CoroutineStart.UNDISPATCHED) { issue(Action.Auto) }
        issue(Action.Auto)
        issue(Action.Stop)
        issue(Action.Off)
        gate.complete(Unit)
        pending.join()
        assertEquals(UNKNOWN, controls.replies[Action.Auto])
        assertTrue(controls.available(Action.Manual, fake.status(null), 1))
        assertEquals(listOf(Action.Auto, Action.Stop, Action.Off), calls)
    }

    @Test fun localRechargeAndRemoteDryers() = runBlocking {
        val local = idle.copy(mode = "Recharge", running = true)
        assertTrue(local.permits(Action.Stop, 0))
        assertFalse(local.permits(Action.Heat, 0))
        val demo = Demo()
        for (action in listOf(Action.Manual, Action.Auto)) {
            assertEquals(true, demo.status(null).armed)
            demo.send(action, Choices())
            assertEquals(false, demo.status(null).armed)
            demo.send(Action.Stop, Choices())
        }
    }

    @Test fun importAndRange() {
        val rows = parse(daily).rows
        assertEquals(10, rows.size)
        assertNull(rows[4].value(6, false))
        assertEquals(69.8, rows.first().value(5, true)!!, 0.001)
        assertEquals(1, cycles(rows).size)
        val subset = filtered(rows, rows[2].stamp..rows[3].stamp, "Purge", null)
        assertEquals(2, subset.size)
        assertEquals(subset, parse(export(subset, false).decodeToString()).rows)
        assertTrue(gap(rows[2], rows[6]))
        val spike = parse(daily.replace("11.1,", "99.9,")).rows
        assertEquals(99.9, points(spike, 4, true).mapNotNull { it.value }.max(), 0.0)
    }

    @Test fun eventsAndClock() {
        val lines = events.trimEnd() + "\n" + events.lines()[1].replace("Stop:", "S22:") +
            "\n1970-01-01,00:00:01,reset\n1970-01-01,00:"
        val parsed = parse(lines)
        assertEquals(3, parsed.rows.size)
        assertTrue(parsed.rows.first().line.contains(", operator"))
        listOf("1970", "Repeated", "back", "Incomplete").forEach { assertTrue(parsed.note.contains(it)) }
        assertEquals(parsed.rows, parse(export(parsed.rows, true).decodeToString()).rows)
    }

    @Test fun readOnlyArchive() = runBlocking {
        val bytes = daily.toByteArray()
        val index = """{"schema":1,"files":[{"id":"a/b","name":"data.csv","kind":"readings","bytes":${bytes.size},"revision":"r1"}]}"""
        var response = Payload(404, byteArrayOf(), "")
        var path = ""
        val api = Archive { path = it; response }
        assertNull(api.index())
        response = Payload(200, """{"schema":1,"files":[]}""".toByteArray(), "")
        assertTrue(api.index()!!.isEmpty())
        response = Payload(200, index.toByteArray(), "")
        val file = api.index()!!.single()
        response = Payload(409, bytes, "text/csv")
        assertNull(api.download(file))
        assertEquals("/api/v1/history/files/a%2Fb?revision=r1", path)
        response = Payload(200, bytes.copyOf(10), "text/csv")
        assertTrue(runCatching { api.download(file) }.isFailure)
        response = Payload(200, bytes, "text/csv")
        assertArrayEquals(bytes, api.download(file))
    }
}
