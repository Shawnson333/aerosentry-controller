package io.aerosentry

import android.app.Application
import android.content.Intent
import android.net.Uri
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.junit4.StateRestorationTester
import androidx.room.Room
import androidx.test.core.app.ApplicationProvider
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [34])
class AndroidTest {
    @get:Rule val compose = createComposeRule()
    private val app get() = ApplicationProvider.getApplicationContext<Application>()

    @Test fun originalAndGrowingReimport() = runBlocking {
        val db = Room.inMemoryDatabaseBuilder(app, Library::class.java).build()
        try {
            val dao = db.records()
            val rows = fixture("2026-12-18.csv")
            val partial = rows.lines().take(5).joinToString("\n", postfix = "\n")
            db.import("A", "daily", partial.toByteArray())
            db.import("A", "daily", rows.toByteArray())
            db.import("A", "daily", rows.toByteArray())
            val original = dao.files().first().first()
            assertArrayEquals(rows.toByteArray(), dao.original(original.id).single())
            val events = fixture("events.csv")
            db.import("A", "events", events.toByteArray())
            db.import("A", "events", events.replace("Stop:", "S09:").toByteArray())
            db.import("B", "daily", rows.toByteArray())
            assertEquals(12, dao.rows("A").first().size)
            db.erase("A")
            assertTrue(dao.rows("A").first().isEmpty())
            assertTrue(dao.original(original.id).isEmpty())
            assertEquals(10, dao.rows("B").first().size)
        } finally { db.close() }
    }

    @Test fun temporaryReadOnlyShare() {
        val intent = shareCsv(Uri.parse("content://io.aerosentry.csv/exports/test.csv"))
        assertEquals(Intent.ACTION_SEND, intent.action)
        assertEquals(Intent.FLAG_GRANT_READ_URI_PERMISSION, intent.flags)
        assertEquals("text/csv", intent.type)
    }

    @Test fun confirmedDemoStartAndStop() {
        val vm = Console(app)
        compose.setContent { Aero(vm) }
        compose.onNodeWithText("Open offline demo").performScrollTo().performClick()
        compose.onNodeWithText("Automatic dryer").performScrollTo().performClick()
        compose.onNodeWithText("Remote dryers cannot arm", substring = true).assertExists()
        compose.onNodeWithText("On minutes", substring = true).assertDoesNotExist()
        compose.onNodeWithText("From engine • % RH", substring = true).performScrollTo().performClick()
        compose.onNodeWithText("25").performClick()
        compose.onNodeWithText("25% RH", substring = true).assertExists()
        compose.onNodeWithText("Simulate").performScrollTo().performClick()
        compose.runOnIdle {
            assertEquals(25, vm.choices.rh)
            assertEquals("Automatic dryer", vm.status?.mode)
            assertEquals(false, vm.status?.armed)
        }
        compose.onNodeWithText("Heat off").assertIsNotEnabled()
        compose.onNodeWithText("Stop cycle").assertIsEnabled().performClick()
        compose.runOnIdle { assertEquals("Idle", vm.status?.mode) }
        compose.onNodeWithText("History").performClick()
        compose.onNode(hasScrollToIndexAction()).performScrollToIndex(2)
        compose.onNodeWithContentDescription("Zoom in").performClick()
        compose.onNodeWithContentDescription("Reset graph").performClick()
    }

    @Test
    @Config(sdk = [34], qualifiers = "w840dp-h900dp")
    fun equipmentAndSettingsOnWideScreen() {
        val vm = Console(app)
        compose.setContent { Aero(vm) }
        compose.onNodeWithText("Open offline demo").performScrollTo().performClick()
        compose.onNodeWithText("Pump").assertDoesNotExist()
        compose.onNodeWithText("Equipment details").assertDoesNotExist()
        compose.onNodeWithText("Dryer settings").assertDoesNotExist()
        compose.onNodeWithText("Ambient RH").assertExists()
        compose.onNodeWithText("Manual dryer").performScrollTo().performClick()
        compose.onNodeWithText("On minutes", substring = true).performClick()
        compose.onNodeWithText("5").performClick()
        compose.onNodeWithText("Off hours", substring = true).assertExists()
        compose.onNodeWithText("From engine • % RH", substring = true).assertDoesNotExist()
        compose.onNodeWithText("Cancel").performScrollTo().performClick()
        compose.runOnIdle { assertEquals(3, vm.choices.minutes) }
        compose.onNodeWithText("Setup").performClick()
        compose.onNodeWithText("Equipment details").performScrollTo().performClick()
        compose.onNodeWithText("Pump").assertExists()
        compose.onNodeWithText("Stop cycle").assertIsDisplayed()
        compose.onNodeWithText("Heat off").assertIsDisplayed()
        compose.onNodeWithText("History").performClick()
        compose.onNodeWithText("Filters").performClick()
        compose.onNodeWithText("Inferred cycle", substring = true).assertExists()
        assertTrue(vm.bridge is Demo)
    }

    @Test fun offlineNavigation() {
        val vm = Console(app)
        val restoration = StateRestorationTester(compose)
        restoration.setContent { Aero(vm) }
        compose.onNodeWithText("Open offline demo").performScrollTo().performClick()
        compose.onNodeWithText("OFFLINE DEMO").assertExists()
        compose.onNodeWithText("Stop cycle").assertIsNotEnabled()
        compose.onNodeWithText("Heat off").assertIsNotEnabled()
        compose.onNodeWithText("Engine Heat").performScrollTo().performClick()
        compose.onNodeWithText("Simulate").performClick()
        compose.onNodeWithText("Heat off").assertIsEnabled().performClick()
        compose.onNodeWithText("Heat off").assertIsNotEnabled()
        compose.onNodeWithText("History").performClick()
        compose.onNodeWithText("SYNTHETIC SAMPLE").assertExists()
        restoration.emulateSavedInstanceStateRestore()
        compose.onNodeWithText("SYNTHETIC SAMPLE").assertExists()
        compose.onNodeWithText("Monitor").performClick()
        compose.onNodeWithText("Idle").assertExists()
        assertTrue(vm.bridge is Demo)
    }
}
