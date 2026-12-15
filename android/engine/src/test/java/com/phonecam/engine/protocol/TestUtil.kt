package com.phonecam.engine.protocol

import org.json.JSONArray
import org.json.JSONObject
import java.io.File

fun String.unhex(): ByteArray = ByteArray(length / 2) { substring(it * 2, it * 2 + 2).toInt(16).toByte() }

fun loadVector(name: String): JSONObject =
    JSONObject(File(System.getProperty("phonecam.vectors"), name).readText())

fun JSONArray.objects(): List<JSONObject> = (0 until length()).map { getJSONObject(it) }

/** xorshift64*, fixed seeds keep failures reproducible. */
class Rng(private var s: Long) {
    fun next(): Long {
        s = s xor (s ushr 12)
        s = s xor (s shl 25)
        s = s xor (s ushr 27)
        return s * 2685821657736338717L
    }

    fun below(n: Int): Int = Math.floorMod(next(), n.toLong()).toInt()
}
