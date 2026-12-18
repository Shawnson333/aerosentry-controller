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
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.*
import androidx.activity.enableEdgeToEdge
import androidx.activity.viewModels
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.*
import androidx.compose.ui.res.painterResource
import androidx.lifecycle.compose.LifecycleResumeEffect

class MainActivity : ComponentActivity() {
    private val model by viewModels<Console>()
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        setContent { Aero(model) }
    }
}

val navy = Color(0xFF092738)
val mint = Color(0xFF69E7D0)
private val day = lightColorScheme(primary = Color(0xFF00695E), background = Color(0xFFF0F5F6),
    surface = Color.White, onSurface = navy, primaryContainer = Color(0xFFB5F4E6), onPrimaryContainer = navy)
private val night = darkColorScheme(primary = mint, onPrimary = navy, background = Color(0xFF061720),
    surface = Color(0xFF112B38), onSurface = Color(0xFFE6F6FF), primaryContainer = Color(0xFF164B4A),
    onPrimaryContainer = mint)

@Composable
fun Aero(vm: Console) {
    MaterialTheme(colorScheme = if (isSystemInDarkTheme()) night else day) {
        var tab by rememberSaveable { mutableIntStateOf(if (vm.bridge == null) 2 else 0) }
        val state = rememberSaveableStateHolder()
        val names = listOf("Monitor", "History", "Setup")
        val icons = listOf(Icons.Default.Home, Icons.Default.DateRange, Icons.Default.Settings)
        LifecycleResumeEffect(vm) {
            vm.foreground(true)
            onPauseOrDispose { vm.foreground(false) }
        }
        BackHandler(tab != 0 && vm.bridge != null) { tab = 0 }
        Surface(color = MaterialTheme.colorScheme.background) {
            BoxWithConstraints(Modifier.fillMaxSize().safeDrawingPadding()) {
                val wide = maxWidth >= 720.dp
                Row {
                    if (wide) NavigationRail(windowInsets = WindowInsets(0)) {
                        names.forEachIndexed { i, name ->
                            NavigationRailItem(tab == i, { tab = i }, { Icon(icons[i], null) }, label = { Text(name) })
                        }
                    }
                    Column(Modifier.weight(1f), horizontalAlignment = Alignment.CenterHorizontally) {
                        Row(Modifier.widthIn(max = 960.dp).fillMaxWidth().padding(18.dp, 8.dp),
                            verticalAlignment = Alignment.CenterVertically) {
                            Icon(painterResource(R.drawable.mark), null, Modifier.size(34.dp), tint = Color.Unspecified)
                            Spacer(Modifier.width(10.dp))
                            Text("AeroSentry", Modifier.weight(1f), fontWeight = FontWeight.Bold, fontSize = 21.sp)
                            Text(if (vm.demo) "OFFLINE DEMO" else if (vm.bridge == null) "OFFLINE" else "PRIVATE",
                                color = MaterialTheme.colorScheme.primary, style = MaterialTheme.typography.labelLarge)
                        }
                        Box(Modifier.weight(1f).widthIn(max = 960.dp).fillMaxWidth()) {
                            state.SaveableStateProvider(tab) {
                                when (tab) {
                                    0 -> Monitor(vm, wide) { tab = 2 }
                                    1 -> HistoryScreen(vm)
                                    else -> Setup(vm) { tab = 0 }
                                }
                            }
                        }
                        if (vm.controls.notice.isNotEmpty()) {
                            Surface(color = MaterialTheme.colorScheme.primaryContainer) {
                                Row(Modifier.widthIn(max = 960.dp).fillMaxWidth().padding(horizontal = 14.dp),
                                    verticalAlignment = Alignment.CenterVertically) {
                                    Text(vm.controls.notice, Modifier.weight(1f).heightIn(max = 90.dp)
                                        .verticalScroll(rememberScrollState()), style = MaterialTheme.typography.bodyMedium)
                                    IconButton({ vm.controls.notice = "" }) {
                                        Icon(Icons.Default.Close, "Dismiss command result")
                                    }
                                }
                            }
                        }
                        if (vm.bridge != null) Stops(vm)
                        if (!wide) NavigationBar(windowInsets = WindowInsets(0)) {
                            names.forEachIndexed { i, name ->
                                NavigationBarItem(tab == i, { tab = i }, { Icon(icons[i], null) }, label = { Text(name) })
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
fun Panel(title: String, content: @Composable ColumnScope.() -> Unit) {
    Surface(Modifier.fillMaxWidth(), shape = RoundedCornerShape(20.dp)) {
        Column(Modifier.padding(18.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Text(title, style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.Bold)
            content()
        }
    }
}

@Composable
fun Caption(value: String) = Text(value, style = MaterialTheme.typography.bodyMedium,
    color = MaterialTheme.colorScheme.onSurfaceVariant)

@Composable
fun ScrollPage(content: @Composable ColumnScope.() -> Unit) {
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(14.dp), content = content)
}

@Composable
fun <T> Pick(label: String, selected: T, options: List<T>, change: (T) -> Unit) {
    var open by remember { mutableStateOf(false) }
    Box {
        OutlinedButton({ open = true }, Modifier.fillMaxWidth().heightIn(min = 48.dp)) {
            Text("$label  ·  $selected", Modifier.weight(1f))
            Icon(Icons.Default.ArrowDropDown, null)
        }
        DropdownMenu(open, { open = false }) {
            options.forEach { option ->
                DropdownMenuItem({ Text(option.toString()) }, { open = false; change(option) })
            }
        }
    }
}

@Composable
private fun Setup(vm: Console, show: () -> Unit) = ScrollPage {
    Text("Connection", style = MaterialTheme.typography.headlineMedium)
    Panel("Private bridge") {
        Caption("Connect Tailscale first. Use your private bridge URL, usually on port 8080. The bridge has no login. Keep it off the public internet.")
        OutlinedTextField(vm.address, { vm.address = it }, Modifier.fillMaxWidth(),
            label = { Text("Bridge URL") }, singleLine = true)
        Caption(if (BuildConfig.HTTP_HOST.isEmpty()) "HTTPS only • private IPv4 or Tailscale .ts.net"
            else "HTTP allowed only for ${BuildConfig.HTTP_HOST}. Prefer private HTTPS.")
        if (vm.setupError.isNotEmpty()) Text(vm.setupError, color = MaterialTheme.colorScheme.error)
        Button({ if (vm.connect(false)) show() }, Modifier.fillMaxWidth(),
            enabled = !vm.busy && vm.controls.pending.isEmpty()) { Text("Check connection • read only") }
        if (vm.bridge != null) Caption("Current • ${vm.activeAddress}")
    }
    Panel("Explore offline") {
        Caption("Try simulated controls and sample charts. No bridge requests. Imported history stays on this device.")
        OutlinedButton({ if (vm.connect(true)) show() }, enabled = !vm.busy && vm.controls.pending.isEmpty()) {
            Text("Open offline demo")
        }
    }
}

@Composable
private fun Stops(vm: Console) {
    Row(Modifier.widthIn(max = 960.dp).fillMaxWidth().padding(10.dp, 4.dp),
        horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        listOf(Action.Stop, Action.Off).forEach { action ->
            val waiting = action in vm.controls.pending
            Button({ vm.command(action) }, Modifier.weight(1f).heightIn(min = 50.dp), enabled = !waiting,
                contentPadding = PaddingValues(6.dp), shape = RoundedCornerShape(14.dp),
                colors = ButtonDefaults.buttonColors(containerColor = if (action == Action.Stop)
                    MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.errorContainer,
                    contentColor = if (action == Action.Stop) MaterialTheme.colorScheme.onError
                    else MaterialTheme.colorScheme.onErrorContainer)) {
                Text(if (waiting) "Waiting…" else action.label, fontWeight = FontWeight.Bold)
            }
        }
    }
}
