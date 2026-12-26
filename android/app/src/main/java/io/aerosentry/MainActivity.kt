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
    surface = Color.White, onSurface = navy, secondaryContainer = Color(0xFFD4F2EC), onSecondaryContainer = navy, primaryContainer = Color(0xFFB5F4E6), onPrimaryContainer = navy)
private val night = darkColorScheme(primary = mint, onPrimary = navy, background = Color(0xFF061720),
    secondaryContainer = Color(0xFF164B4A), onSecondaryContainer = mint,
    surface = Color(0xFF112B38), onSurface = Color(0xFFE6F6FF), primaryContainer = Color(0xFF164B4A),
    onPrimaryContainer = mint)

@Composable
fun Aero(vm: ConsoleUi, initialTab: Int = if (vm.bridge == null) 2 else 0) {
    MaterialTheme(colorScheme = if (isSystemInDarkTheme()) night else day) {
        var tab by rememberSaveable { mutableIntStateOf(initialTab) }
        val state = rememberSaveableStateHolder()
        var age by remember(vm.received) { mutableLongStateOf(vm.age) }
        LaunchedEffect(vm.received, vm.bridge) {
            while (vm.bridge != null) {
                age = vm.age
                kotlinx.coroutines.delay(1000)
            }
        }
        val names = listOf("Monitor", "History", "Setup")
        val icons = listOf(Icons.Default.Home, Icons.Default.DateRange, Icons.Default.Settings)
        if (!androidx.compose.ui.platform.LocalInspectionMode.current) {
            LifecycleResumeEffect(vm) {
                vm.foreground(true)
                onPauseOrDispose { vm.foreground(false) }
            }
            BackHandler(tab != 0 && vm.bridge != null) { tab = 0 }
        }
        Surface(color = MaterialTheme.colorScheme.background) {
            BoxWithConstraints(Modifier.fillMaxSize().safeDrawingPadding()) {
                val wide = maxWidth >= 720.dp && maxHeight >= 360.dp
                Row {
                    if (wide) NavigationRail(windowInsets = WindowInsets(0), containerColor = MaterialTheme.colorScheme.surface) {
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
                            if (vm.demo) Text("OFFLINE DEMO",
                                color = MaterialTheme.colorScheme.primary, style = MaterialTheme.typography.labelLarge)
                        }
                        Box(Modifier.weight(1f).widthIn(max = 960.dp).fillMaxWidth()) {
                            state.SaveableStateProvider(tab) {
                                when (tab) {
                                    0 -> Monitor(vm, wide, age) { tab = 2 }
                                    1 -> HistoryScreen(vm)
                                    else -> Setup(vm, age) { tab = 0 }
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
                        if (vm.bridge != null) Stops(vm, age)
                        if (!wide) NavigationBar(windowInsets = WindowInsets(0), containerColor = MaterialTheme.colorScheme.surface) {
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
    Surface(Modifier.fillMaxWidth(), shape = RoundedCornerShape(16.dp)) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(title, style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.Bold)
            content()
        }
    }
}

@Composable
fun Disclosure(title: String, summary: String = "", content: @Composable ColumnScope.() -> Unit) {
    var expanded by rememberSaveable { mutableStateOf(false) }
    Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Row(Modifier.fillMaxWidth().clickable(
            onClickLabel = if (expanded) "Collapse" else "Expand"
        ) { expanded = !expanded }.heightIn(min = 48.dp),
            verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text(title, style = MaterialTheme.typography.titleSmall)
                if (summary.isNotBlank()) Caption(summary)
            }
            Text(if (expanded) "Hide" else "Show", color = MaterialTheme.colorScheme.primary,
                style = MaterialTheme.typography.labelLarge)
        }
        if (expanded) content()
    }
}

@Composable
fun Caption(value: String) = Text(value, style = MaterialTheme.typography.bodyMedium,
    color = MaterialTheme.colorScheme.onSurfaceVariant)

@Composable
fun ScrollPage(content: @Composable ColumnScope.() -> Unit) {
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp, vertical = 8.dp),
        verticalArrangement = Arrangement.spacedBy(14.dp), content = content)
}

@Composable
fun <T> Pick(label: String, selected: T, options: List<T>, change: (T) -> Unit) {
    var open by remember { mutableStateOf(false) }
    Box {
        OutlinedButton({ open = true }, Modifier.fillMaxWidth().heightIn(min = 48.dp), shape = RoundedCornerShape(12.dp)) {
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
private fun Setup(vm: ConsoleUi, age: Long, show: () -> Unit) = ScrollPage {
    Panel("Private bridge") {
        Caption("Connect to Tailscale. Keep the bridge private because it has no login.")
        OutlinedTextField(vm.address, { vm.address = it }, Modifier.fillMaxWidth(),
            label = { Text("Bridge URL") }, singleLine = true)
        Caption(if (BuildConfig.HTTP_HOST.isEmpty()) "HTTPS only • private IPv4 or Tailscale .ts.net"
            else "Private HTTPS or HTTP on ${BuildConfig.HTTP_HOST}")
        if (vm.setupError.isNotEmpty()) Text(vm.setupError, color = MaterialTheme.colorScheme.error)
        Button({ if (vm.connect(false)) show() }, Modifier.fillMaxWidth(),
            enabled = !vm.busy && vm.controls.pending.isEmpty()) { Text("Check connection") }
        if (vm.bridge != null && vm.activeAddress != vm.address.trim()) Caption("Active • ${vm.activeAddress}")
    }
    if (vm.bridge != null) Details(vm, vm.status?.takeIf { it.linked && age in 0..24 })
    Panel("Explore offline") {
        Caption("Simulated controls and charts. No bridge connection.")
        OutlinedButton({ if (vm.connect(true)) show() }, enabled = !vm.busy && vm.controls.pending.isEmpty()) {
            Text("Open offline demo")
        }
    }
}

@Composable
private fun Stops(vm: ConsoleUi, age: Long) {
    Row(Modifier.widthIn(max = 960.dp).fillMaxWidth().padding(16.dp, 6.dp),
        horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        listOf(Action.Stop, Action.Off).forEach { action ->
            val waiting = action in vm.controls.pending
            Button({ vm.command(action) }, Modifier.weight(1f).heightIn(min = 50.dp), enabled = vm.controls.available(action, vm.status, age),
                contentPadding = PaddingValues(6.dp), shape = RoundedCornerShape(14.dp),
                colors = ButtonDefaults.buttonColors(
                    containerColor = MaterialTheme.colorScheme.errorContainer,
                    contentColor = MaterialTheme.colorScheme.onErrorContainer)) {
                Text(if (waiting) "Waiting…" else action.label, fontWeight = FontWeight.Bold)
            }
        }
    }
}
