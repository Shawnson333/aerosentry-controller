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
import androidx.activity.compose.BackHandler
import androidx.compose.ui.platform.LocalInspectionMode
import java.util.Locale

private fun Boolean?.state(yes: String = "On", no: String = "Off") = when (this) {
    true -> yes
    false -> no
    null -> "Unknown"
}
fun Double?.display(unit: String) = this?.let { "%.1f".format(Locale.US, it) + " " + unit } ?: "Unavailable"

@Composable
fun Monitor(vm: ConsoleUi, wide: Boolean, age: Long, setup: () -> Unit) {
    if (vm.bridge == null) {
        ScrollPage { Button(setup) { Text("Choose a connection") } }
        return
    }
    var dryer by remember(vm.bridge, vm.controls.revision) { mutableStateOf<Action?>(null) }
    dryer?.let { action ->
        if (!LocalInspectionMode.current) BackHandler { dryer = null }
        DryerSetup(vm, action, age) { dryer = null }
        return
    }
    val s = vm.status
    val good = s?.linked == true && age < 25
    val live = s.takeIf { good }
    val connection = when {
        vm.error.isNotEmpty() -> vm.error
        s == null -> "Checking bridge…"
        !s.linked -> "Controller disconnected"
        !good -> "Stale response"
        vm.demo -> "Simulated link"
        else -> "Connected"
    }
    ScrollPage {
        Surface(color = navy, contentColor = Color.White, shape = RoundedCornerShape(20.dp),
            modifier = Modifier.fillMaxWidth()) {
            Column(Modifier.padding(18.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text("●  $connection", Modifier.weight(1f), color = if (good) mint else Color(0xFFFFCC87),
                        style = MaterialTheme.typography.labelLarge)
                    if (vm.received > 0) Text("Reply ${age}s ago", color = muted,
                        style = MaterialTheme.typography.bodySmall)
                }
                Text(live?.mode ?: "Awaiting status", style = MaterialTheme.typography.headlineLarge,
                    fontWeight = FontWeight.SemiBold)
                if (live != null) {
                    if (live.ready != true) Text("Relays ${live.ready.state("ready", "unavailable")}", color = warning)
                    HorizontalDivider(color = Color(0xFF365465))
                    Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                        listOf(Triple("From engine", live.from, live.fromAtAmbient),
                            Triple("To engine", live.to, live.toAtAmbient)).forEach { (name, raw, corrected) ->
                            val value = corrected ?: raw
                            Column(Modifier.weight(1f)) {
                                Text(name + if (corrected == null) " (raw)" else " @ ambient",
                                    color = muted, style = MaterialTheme.typography.labelLarge)
                                Text(if (value != null && value > 100) ">100% RH" else value.display("% RH"),
                                    color = if (value == null) warning else mint,
                                    fontWeight = FontWeight.SemiBold, fontSize = when {
                                        value == null -> 15.sp
                                        wide -> 30.sp
                                        else -> 22.sp
                                    })
                            }
                        }
                    }
                    HorizontalDivider(color = Color(0xFF365465))
                    Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                        listOf("Ambient temp" to live.ambientC?.let { it * 1.8 + 32 }.display("°F"),
                            "Ambient RH" to live.ambientRh.display("% RH")).forEach { (name, value) ->
                            Column(Modifier.weight(1f)) {
                                Text(name, color = muted, style = MaterialTheme.typography.labelLarge)
                                Text(value, fontWeight = FontWeight.Medium, fontSize = 18.sp)
                            }
                        }
                    }
                    if (live.running == true && live.armed == true) Text("Auto Recharge armed", color = warning)
                    if (live.mode.contains("recharge", ignoreCase = true)) {
                        Text("Stopping a hot Recharge starts controlled cool-down.", color = warning)
                    }
                }
                s?.note?.takeIf { it.isNotBlank() }?.let { Text(it, color = warning) }
            }
        }
        if (!good) Text("Stops cannot be confirmed offline. Check the machine in person.",
            color = MaterialTheme.colorScheme.error)
        vm.controls.pending.forEach { Text("${it.label} • waiting for reply…") }
        Starts(vm, age) { dryer = it }
    }
}

private val muted = Color(0xFFB0C9D4)
private val warning = Color(0xFFFFCC87)

@Composable
private fun Reading(label: String, value: String) {
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Text(label, Modifier.weight(1f), style = MaterialTheme.typography.bodyMedium)
        Text(value, Modifier.weight(1f), textAlign = androidx.compose.ui.text.style.TextAlign.End,
            fontWeight = FontWeight.SemiBold, style = MaterialTheme.typography.bodyMedium)
    }
}

@Composable
internal fun Details(vm: ConsoleUi, live: Snapshot?) {
    Surface(Modifier.fillMaxWidth(), shape = RoundedCornerShape(16.dp)) {
        Column(Modifier.padding(horizontal = 16.dp, vertical = 4.dp)) {
            Disclosure("Equipment details", "Outputs, sensors and Auto Recharge") {
                Reading("Cycle", live?.running.state("Running", "Stopped"))
                Reading("Relays", live?.ready.state("Ready", "Unavailable"))
                Reading("Engine Heat", live?.engine.state("Armed", "Off"))
                Reading("Heat output", live?.energized.state("Energized", "Off"))
                Reading("Pump", live?.pump.state())
                Reading("Chamber heater", live?.heater.state())
                Reading("Fan", live?.fan.state())
                Reading("Valve", live?.valve.state("Open", "Closed"))
                Reading("Chamber", live?.chamber.display("°F"))
                Reading("Chip", live?.chip.display("°C"))
                Caption("Sensor age unavailable")
                HorizontalDivider()
                Reading("Auto Recharge", when (live?.running) {
                    true -> live.armed.state("Armed", "Unarmed")
                    false -> "Local setting · ${live.armed.state()}"
                    null -> "Unknown"
                })
                Caption("Only a local dryer start can arm Auto Recharge. Check locks and saturation at the machine.")
                Spacer(Modifier.height(4.dp))
            }
            HorizontalDivider()
            Disclosure("Bridge and replies") {
                Caption(vm.activeAddress)
                vm.controls.replies.entries.reversed().forEach { (action, result) ->
                    Text("This phone · ${action.label}\n$result")
                }
                vm.status?.shared?.takeIf { it.isNotBlank() }?.let {
                    Caption("Shared reply · any client\n$it")
                }
                Spacer(Modifier.height(4.dp))
            }
        }
    }
}

@Composable
private fun Starts(vm: ConsoleUi, age: Long, configure: (Action) -> Unit) = Panel("Start") {
    val c = vm.choices
    var confirm by remember(vm.bridge, vm.controls.revision) { mutableStateOf<Action?>(null) }
    BoxWithConstraints(Modifier.fillMaxWidth()) {
        val columns = if (maxWidth.value / androidx.compose.ui.platform.LocalDensity.current.fontScale >= 286f) 2 else 1
        Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Action.entries.filter { it.start }.chunked(columns).forEach { actions ->
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    actions.forEach { a ->
                        FilledTonalButton({
                            if (a == Action.Manual || a == Action.Auto) configure(a) else confirm = a
                        }, Modifier.weight(1f).heightIn(min = 48.dp),
                            shape = RoundedCornerShape(12.dp), contentPadding = PaddingValues(8.dp),
                            enabled = vm.controls.available(a, vm.status, age)) { Text(a.label) }
                    }
                }
            }
        }
    }
    confirm?.let { a ->
        if (vm.status == null) {
            LaunchedEffect(Unit) { confirm = null }
            return@let
        }
        val summary = if (a.settings)
            "This can update all three dryer settings, even for Purge.\n\nOn ${c.minutes} min • Off ${c.hours} h\nFrom engine target ${c.rh}% raw RH\n\nRemote dryers cannot arm Auto Recharge."
        else "Engine Heat will use the settings saved at the machine. Check the unit’s settings and surroundings before starting."
        AlertDialog(onDismissRequest = { confirm = null }, title = { Text("Start ${a.label}?") },
            text = { Text("${vm.activeAddress}\n\n$summary", Modifier.verticalScroll(rememberScrollState())) },
            confirmButton = {
                Button({ confirm = null; vm.command(a) }, enabled = vm.controls.available(a, vm.status, age)) {
                    Text(if (vm.demo) "Simulate" else "Start")
                }
            }, dismissButton = { TextButton({ confirm = null }) { Text("Cancel") } })
    }
}

@Composable
internal fun DryerSetup(vm: ConsoleUi, action: Action, age: Long, close: () -> Unit) {
    var draft by remember(action) { mutableStateOf(vm.choices) }
    val enabled = vm.controls.available(action, vm.status, age)
    ScrollPage {
        Text(action.label, style = MaterialTheme.typography.headlineMedium, fontWeight = FontWeight.SemiBold)
        Panel(if (action == Action.Manual) "Cycle timing" else "Humidity target") {
            if (action == Action.Manual) {
                Pick("On minutes", draft.minutes, (1..5).toList()) { draft = draft.copy(minutes = it) }
                Pick("Off hours", draft.hours, (1..3).toList()) { draft = draft.copy(hours = it) }
            } else {
                Pick("From engine • % RH", draft.rh, listOf(15, 20, 25, 30)) { draft = draft.copy(rh = it) }
            }
            HorizontalDivider()
            Caption("All three phone settings are sent to the unit.")
            Text("${draft.minutes} min on · ${draft.hours} h off · ${draft.rh}% RH")
            Caption("Remote dryers cannot arm Auto Recharge.")
        }
        Caption(vm.activeAddress)
        if (!enabled) Text(vm.error.ifBlank { "Dryer unavailable. Check controller status." },
            color = MaterialTheme.colorScheme.error)
        Button({
            if (vm.controls.available(action, vm.status, vm.age)) {
                vm.choices = draft
                close()
                vm.command(action)
            }
        }, Modifier.fillMaxWidth().heightIn(min = 50.dp), enabled = enabled) {
            Text(if (vm.demo) "Simulate" else "Start")
        }
        OutlinedButton(close, Modifier.fillMaxWidth().heightIn(min = 48.dp)) { Text("Cancel") }
    }
}
