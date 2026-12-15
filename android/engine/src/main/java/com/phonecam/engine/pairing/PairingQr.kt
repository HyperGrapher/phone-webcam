package com.phonecam.engine.pairing

import java.net.URLDecoder
import java.util.Base64

/** Contents of the PC's pairing QR code (architecture 3.4, `protocol/spec.md`). */
class PairingQr(val pcId: ByteArray, val key: ByteArray, val pcName: String, val ips: List<String>) {
    companion object {
        /** Returns null for anything that is not a valid v1 pairing text. Never throws. */
        fun parse(text: String): PairingQr? = try {
            parseOrThrow(text.trim())
        } catch (_: Exception) {
            null
        }

        private fun parseOrThrow(text: String): PairingQr? {
            val prefix = "phonecam://pair?"
            if (!text.startsWith(prefix)) return null
            val params = HashMap<String, String>()
            for (part in text.substring(prefix.length).split('&')) {
                val eq = part.indexOf('=')
                if (eq < 0) continue
                // URLDecoder turns '+' into a space; the spec percent-encodes spaces, so protect '+'.
                params[part.substring(0, eq)] = URLDecoder.decode(part.substring(eq + 1).replace("+", "%2B"), "UTF-8")
            }
            if (params["v"] != "1") return null
            val dec = Base64.getUrlDecoder()
            val pc = dec.decode(params["pc"] ?: return null)
            val key = dec.decode(params["k"] ?: return null)
            if (pc.size != 16 || key.size != 32) return null
            val ips = (params["h"] ?: "").split(',').map { it.trim() }.filter { it.isNotEmpty() }
            return PairingQr(pc, key, params["n"] ?: "", ips)
        }
    }
}
