package io.aerosentry

import android.content.Intent
import android.content.res.Configuration
import android.net.Uri
import androidx.compose.runtime.*
import androidx.compose.ui.tooling.preview.Preview
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.flowOf
import kotlinx.coroutines.launch

@Preview(name = "Monitor", widthDp = 390, heightDp = 844)
@Preview(name = "Monitor • dark", widthDp = 390, heightDp = 844, uiMode = Configuration.UI_MODE_NIGHT_YES)
@Preview(name = "Monitor • tablet", widthDp = 1024, heightDp = 768)
@Composable
fun MonitorPreview() = PreviewTab(0)

@Preview(name = "Monitor • cycle and heat on", widthDp = 390, heightDp = 844)
@Composable
fun ActiveMonitorPreview() = PreviewTab(0, active = true)

@Preview(name = "History", widthDp = 390, heightDp = 844)
@Preview(name = "History • dark", widthDp = 390, heightDp = 844, uiMode = Configuration.UI_MODE_NIGHT_YES)
@Composable
fun HistoryPreview() = PreviewTab(1)

@Preview(name = "Setup", widthDp = 390, heightDp = 844)
@Preview(name = "Setup • dark", widthDp = 390, heightDp = 844, uiMode = Configuration.UI_MODE_NIGHT_YES)
@Composable
fun SetupPreview() = PreviewTab(2)

@Composable
private fun PreviewTab(tab: Int, active: Boolean = false) {
    val scope = rememberCoroutineScope()
    Aero(remember(scope, tab, active) { PreviewConsole(scope, tab != 2, active) }, initialTab = tab)
}

private class PreviewConsole(private val scope: CoroutineScope, connected: Boolean, active: Boolean) : ConsoleUi {
    private val simulation = Demo(active)
    override var bridge by mutableStateOf(if (connected) simulation else null)
    override val demo get() = bridge != null
    override var status by mutableStateOf(bridge?.current)
    override val controls = Controls()
    override var choices by mutableStateOf(Choices())
    override var address by mutableStateOf("https://hangar.example.ts.net")
    override val activeAddress = "Offline demo"
    override val error = ""
    override var setupError by mutableStateOf("")
    override val received = 1L
    override val age = 2L
    override fun foreground(value: Boolean) = Unit

    override fun connect(sample: Boolean): Boolean {
        if (!sample) {
            setupError = "Preview only. Choose the offline demo."
            return false
        }
        setupError = ""
        bridge = simulation
        status = simulation.current
        return true
    }

    override fun command(action: Action) {
        scope.launch {
            controls.issue(simulation, action, choices, status, age)
            status = simulation.current
        }
    }

    override val device = "Hangar 1"
    override val files = MutableStateFlow(emptyList<Source>())
    override fun rows(unit: String) = flowOf(emptyList<Entry>())
    override val busy = false
    override val message = ""
    override val archiveFiles = emptyList<RemoteFile>()
    override var sharing: Intent? = null
    override fun select(unit: String) = Unit
    override fun load(uri: Uri) = Unit
    override fun archive(file: RemoteFile?) = Unit
    override fun erase() = Unit
    override fun prepare(source: Source?, rows: List<Entry>, events: Boolean, share: Boolean, create: () -> Unit) = Unit
    override fun save(uri: Uri?) = Unit
}
