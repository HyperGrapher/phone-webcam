package com.phonecam.engine

import android.os.Build
import com.phonecam.engine.caps.CapsProbe
import expo.modules.kotlin.exception.CodedException
import expo.modules.kotlin.modules.Module
import expo.modules.kotlin.modules.ModuleDefinition
import expo.modules.kotlin.records.Field
import expo.modules.kotlin.records.Record

class StartOptions : Record {
    @Field val cameraId: String = ""
    @Field val width: Int = 1920
    @Field val height: Int = 1080
    @Field val fps: Int = 30
    @Field val bitrate: Int = 8_000_000
    @Field val mic: Boolean = true
    @Field val noiseSuppressor: Boolean = true
    @Field val echoCanceler: Boolean = false
    @Field val debugPlaintext: Boolean = false
    @Field val port: Int = 47110
}

/**
 * JS surface of the engine: getCaps(), start(options), stop(), events onState / onStats, and the
 * PhoneCamPreview view. Frames never cross the bridge (decision D8).
 */
class PhoneCamEngineModule : Module() {
    private var engine: StreamEngine? = null

    private fun engine(): StreamEngine {
        val ctx = appContext.reactContext ?: throw CodedException("No Android context")
        return engine ?: StreamEngine(ctx.applicationContext) { name, body -> sendEvent(name, body) }.also { engine = it }
    }

    override fun definition() = ModuleDefinition {
        Name("PhoneCamEngine")

        Constants("minSdk" to 26, "sdk" to Build.VERSION.SDK_INT)

        Events("onState", "onStats")

        Function("version") { "0.2.0" }

        /** JSON string: { encoder, cameras: [{ id, facing, modes: [{ width, height, fps, label, bitrate }] }] }. */
        AsyncFunction("getCaps") {
            val ctx = appContext.reactContext ?: throw CodedException("No Android context")
            CapsProbe.toJson(ctx)
        }

        Function("localAddress") { StreamEngine.localAddress() }

        AsyncFunction("start") { o: StartOptions ->
            val cfg = StreamConfig(
                o.cameraId, o.width, o.height, o.fps, o.bitrate, o.mic,
                o.noiseSuppressor, o.echoCanceler, o.debugPlaintext, o.port,
            )
            engine().start(cfg, PreviewRegistry.texture)
        }

        AsyncFunction("stop") { engine?.stop() }

        OnDestroy { engine?.stop() }

        View(PreviewView::class) { }
    }
}
