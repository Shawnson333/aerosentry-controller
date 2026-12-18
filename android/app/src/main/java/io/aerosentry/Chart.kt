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
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.detectTransformGestures
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import kotlin.math.abs

val metrics = listOf("To RH", "To temperature", "From RH", "From temperature",
    "Ambient RH", "Ambient temperature", "Chamber", "Vent", "Pump", "Chamber heater",
    "Fan", "Valve", "Engine Heat armed", "Engine Heat output")

fun unitFor(column: Int, fahrenheit: Boolean) = when (column) {
    4, 6, 8 -> "% RH"
    5, 7, 9, 10 -> if (fahrenheit) "°F" else "°C"
    11 -> "Pa"
    else -> "• 1 on / 0 off"
}

data class Point(val row: Entry, val value: Double?)
fun points(rows: List<Entry>, column: Int, fahrenheit: Boolean) =
    rows.map { Point(it, it.value(column, fahrenheit)) }

@Composable
fun Chart(rows: List<Entry>, events: List<Entry>, column: Int, fahrenheit: Boolean) {
    val unit = unitFor(column, fahrenheit)
    val first = rows.first().stamp
    val span = maxOf(1L, rows.last().stamp - first)
    var zoom by rememberSaveable(first, span) { mutableFloatStateOf(1f) }
    var pan by rememberSaveable(first, span) { mutableFloatStateOf(0f) }
    var cursor by rememberSaveable(first, span) { mutableFloatStateOf(0.5f) }
    val duration = span.toDouble() / zoom
    val left = first + span * pan.toDouble()
    val series = remember(rows, column, fahrenheit) { points(rows, column, fahrenheit) }
    val shown = remember(series, left, duration) { series.filter { it.row.stamp.toDouble() in left..(left + duration) } }
    val selected = shown.minByOrNull { abs(it.row.stamp - left - duration * cursor) }
    val values = shown.mapNotNull { it.value }
    val low = values.minOrNull()
    val high = values.maxOrNull()
    val bottom = if (column >= 12) 0.0 else low ?: 0.0
    val scale = if (column >= 12) 1.0 else (high ?: 0.0) - bottom
    val summary = "Min ${low.display(unit)}   /   Max ${high.display(unit)}"
    fun move(factor: Float, shift: Float) {
        val next = (zoom * factor).coerceIn(1f, 128f)
        pan = (pan + (0.5f - shift) / zoom - 0.5f / next).coerceIn(0f, 1f - 1f / next)
        zoom = next
    }
    Caption(summary)
    Canvas(Modifier.fillMaxWidth().height(200.dp).background(navy, RoundedCornerShape(14.dp))
        .semantics { contentDescription = summary }
        .pointerInput(first, span) {
            detectTransformGestures { _, delta, factor, _ -> move(factor, delta.x / size.width) }
        }.pointerInput(Unit) { detectTapGestures { cursor = it.x / size.width } }) {
        val width = size.width - 24f
        fun x(stamp: Long) = 12f + ((stamp - left) / duration).toFloat() * width
        for (i in 1..4) {
            val y = size.height * i / 5
            drawLine(Color(0xFF345261), Offset(12f, y), Offset(size.width - 12f, y))
        }
        events.filter { it.stamp.toDouble() in left..(left + duration) }.forEach {
            val at = x(it.stamp)
            drawLine(Color(0xFFFFB663), Offset(at, 10f), Offset(at, size.height - 10f), 4f)
        }
        var last: Offset? = null
        shown.forEachIndexed { i, p ->
            val here = p.value?.let {
                val ratio = if (scale == 0.0) 0.5f else ((it - bottom) / scale).toFloat()
                Offset(x(p.row.stamp), size.height * (0.9f - 0.8f * ratio))
            }
            val prev = last
            if (here != null) {
                if (prev != null && !gap(shown[i - 1].row, p.row)) {
                    val corner = if (column < 12) prev else Offset(here.x, prev.y)
                    if (column >= 12) drawLine(mint, prev, corner, 4f)
                    drawLine(mint, corner, here, 4f)
                }
                drawCircle(mint, 3f, here)
            }
            last = here
        }
        selected?.let {
            val at = x(it.row.stamp)
            drawLine(Color.White, Offset(at, 4f), Offset(at, size.height - 4f), 2f)
        }
    }
    Text(if (selected == null) "No readings in view" else "${selected.row.time}   •   ${selected.value.display(unit)}")
    Caption("Tap for values • pinch to zoom • drag to pan • amber marks events")
    Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.SpaceBetween) {
        TextButton({ move(1f, 0.4f) }, Modifier.semantics { contentDescription = "Pan earlier" }) { Text("←") }
        TextButton({ move(0.5f, 0f) }, Modifier.semantics { contentDescription = "Zoom out" }) { Text("−") }
        TextButton({ move(0f, 0f) }, Modifier.semantics { contentDescription = "Reset graph" }) { Text("Reset") }
        TextButton({ move(2f, 0f) }, Modifier.semantics { contentDescription = "Zoom in" }) { Text("+") }
        TextButton({ move(1f, -0.4f) }, Modifier.semantics { contentDescription = "Pan later" }) { Text("→") }
    }
}
