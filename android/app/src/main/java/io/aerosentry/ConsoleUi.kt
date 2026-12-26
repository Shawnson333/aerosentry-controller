package io.aerosentry

import android.content.Intent
import android.net.Uri
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.StateFlow

/** Screen state and user actions shared by the activity and the offline design previews. */
interface ConsoleUi {
    var address: String
    var choices: Choices
    val device: String
    val bridge: Bridge?
    val activeAddress: String
    val status: Snapshot?
    val error: String
    val setupError: String
    val received: Long
    val controls: Controls
    val demo: Boolean
    val age: Long
    fun connect(sample: Boolean): Boolean
    fun foreground(value: Boolean)
    fun command(action: Action)

    val files: StateFlow<List<Source>>
    fun rows(unit: String): Flow<List<Entry>>
    val busy: Boolean
    val message: String
    val archiveFiles: List<RemoteFile>
    var sharing: Intent?
    fun select(unit: String)
    fun load(uri: Uri)
    fun archive(file: RemoteFile? = null)
    fun erase()
    fun prepare(source: Source?, rows: List<Entry>, events: Boolean, share: Boolean, create: () -> Unit)
    fun save(uri: Uri?)
}
