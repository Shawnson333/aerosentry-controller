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
import kotlinx.coroutines.delay
import java.util.Locale

private fun Boolean?.state(yes: String = "On", no: String = "Off") = when (this) {
    true -> yes
    false -> no
    null -> "Unknown"
}
fun Double?.display(unit: String) = this?.let { "%.1f".format(Locale.US, it) + " " + unit } ?: "Unavailable"

@Composable
fun Monitor(vm: Console, wide: Boolean, setup: () -> Unit) {
    if (vm.bridge == null) {
        ScrollPage { Button(setup) { Text("Choose a connection") } }
        return
    }
    var age by remember(vm.received) { mutableLongStateOf(vm.age) }
    LaunchedEffect(vm.received) { while (true) { age = vm.age; delay(1000) } }
    val s = vm.status
    val good = s?.linked == true && age < 25
    val live = s.takeIf { good }
    val connection = when {
        vm.error.isNotEmpty() -> vm.error
        s == null -> "Checking bridge…"
        !s.linked -> "Controller disconnected"
        !good -> "Stale response"
        vm.demo -> "Simulated link"
        else -> "Controller connected"
    }
    ScrollPage {
        Surface(color = navy, contentColor = Color.White, shape = RoundedCornerShape(24.dp), modifier = Modifier.fillMaxWidth()) {
            Column(Modifier.padding(20.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text("●  $connection", color = if (good) mint else Color(0xFFFFCC87))
                Text(live?.mode ?: "Awaiting status", style = MaterialTheme.typography.headlineLarge, fontWeight = FontWeight.Bold)
                if (live != null) {
                    Text("${live.running.state("Running", "Stopped")}   /   Relays ${live.ready.state("ready", "unavailable")}")
                    HorizontalDivider(color = Color(0xFF365465))
                    Row {
                        listOf("From engine" to live.from, "To engine" to live.to).forEach { (name, value) ->
                            Column(Modifier.weight(1f)) {
                                Text(name, color = Color(0xFFB0C9D4))
                                Text(value.display("% RH"), color = mint, fontWeight = FontWeight.Bold,
                                    fontSize = if (wide) 30.sp else 20.sp)
                            }
                        }
                    }
                    Text("Chamber  ${live.chamber.display("°F")}   •   Chip  ${live.chip.display("°C")}")
                }
                if (vm.received > 0) Text("Response $age s ago • sensor age unavailable",
                    color = Color(0xFFB0C9D4), style = MaterialTheme.typography.bodySmall)
                if (!s?.note.isNullOrBlank()) Text(s!!.note)
            }
        }
        if (!good) Text("Stops cannot be confirmed offline. Check the machine in person.",
            color = MaterialTheme.colorScheme.error)
        if (vm.controls.pending.isNotEmpty() || vm.controls.replies.isNotEmpty()) Panel("This phone") {
            vm.controls.pending.forEach { Text("${it.label} • waiting for reply…") }
            vm.controls.replies.entries.reversed().forEach { (action, result) -> Text("${action.label} • $result") }
        }
        Caption("Stop cycle leaves Engine Heat unchanged. A hot Recharge enters controlled cool-down. Heat off stops Engine Heat only.")
        if (wide) Row(horizontalArrangement = Arrangement.spacedBy(14.dp)) {
            Column(Modifier.weight(1f)) { Outputs(live) }
            Column(Modifier.weight(1f)) { Starts(vm, age) }
        } else {
            Outputs(live)
            Starts(vm, age)
        }
        Caption("Bridge • ${vm.activeAddress}")
        if (!s?.shared.isNullOrBlank()) Caption("Shared reply • may be from another client\n${s!!.shared}")
    }
}

@Composable
private fun Outputs(s: Snapshot?) = Panel("Outputs") {
    listOf("Engine Heat" to s?.engine.state("Armed", "Off"),
        "Engine Heat output" to s?.energized.state("Energized", "Off"),
        "Pump" to s?.pump.state(), "Chamber heater" to s?.heater.state(),
        "Fan" to s?.fan.state(), "Valve" to s?.valve.state("Open", "Closed")).forEach { (name, state) ->
        Row {
            Text(name, Modifier.weight(1f))
            Text(state, fontWeight = FontWeight.SemiBold)
        }
    }
    HorizontalDivider()
    Caption("Auto Recharge • " + when (s?.running) {
        true -> s.armed.state("armed for this cycle", "unarmed")
        false -> "local preference ${s.armed.state()}"
        null -> "unknown"
    })
    Caption("Only a local dryer start can arm Auto Recharge. Check a wet-bed lock or saturation at the machine.")
}

@Composable
private fun Starts(vm: Console, age: Long) = Panel("Start controls") {
    val c = vm.choices
    var confirm by remember(vm.bridge, vm.controls.revision) { mutableStateOf<Action?>(null) }
    Caption("App choices • saved unit settings are unavailable")
    Pick("On minutes", c.minutes, (1..5).toList()) { vm.choices = c.copy(minutes = it) }
    Pick("Off hours", c.hours, (1..3).toList()) { vm.choices = c.copy(hours = it) }
    Pick("From engine • % RH", c.rh, listOf(15, 20, 25, 30)) { vm.choices = c.copy(rh = it) }
    Action.entries.filter { it.start }.forEach { a ->
        Button({ confirm = a }, Modifier.fillMaxWidth().heightIn(min = 48.dp),
            enabled = vm.controls.available(a, vm.status, age)) { Text(a.label) }
    }
    confirm?.let { a ->
        if (vm.status == null) {
            LaunchedEffect(Unit) { confirm = null }
            return@let
        }
        val summary = if (a.settings)
            "This can update all three dryer settings, even for Purge.\n\nOn ${c.minutes} min • Off ${c.hours} h\nFrom engine target ${c.rh}% RH\n\nRemote dryers cannot arm Auto Recharge."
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
