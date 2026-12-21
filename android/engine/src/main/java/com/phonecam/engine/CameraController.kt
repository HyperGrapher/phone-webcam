package com.phonecam.engine

import android.annotation.SuppressLint
import android.content.Context
import android.hardware.camera2.CameraAccessException
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.os.Handler
import android.os.HandlerThread
import android.util.Range
import android.view.Surface
import com.phonecam.engine.caps.CapsLogic
import com.phonecam.engine.caps.FpsRange

/** Camera2: one repeating record request targeting the encoder Surface and an optional preview Surface. */
class CameraController(private val context: Context) {
    private var thread: HandlerThread? = null
    private var handler: Handler? = null
    private var device: CameraDevice? = null
    private var session: CameraCaptureSession? = null
    @Volatile private var closed = false

    private var fps = 30
    private var afModes: List<Int> = emptyList()
    private var onReadyCb: () -> Unit = {}
    private var onErrorCb: (String) -> Unit = {}
    /** The encoder's Surface first, then the preview if there is one. */
    @Volatile private var targets: List<Surface> = emptyList()

    @SuppressLint("MissingPermission") // the UI requests CAMERA before start
    fun open(
        cameraId: String,
        surfaces: List<Surface>,
        fps: Int,
        onReady: () -> Unit,
        onError: (String) -> Unit,
    ) {
        this.fps = fps
        onReadyCb = onReady
        onErrorCb = onError
        targets = surfaces
        val t = HandlerThread("phonecam-camera").also { it.start() }
        thread = t
        val h = Handler(t.looper)
        handler = h
        val mgr = context.getSystemService(Context.CAMERA_SERVICE) as CameraManager
        val ch = mgr.getCameraCharacteristics(cameraId)
        ranges = (ch.get(CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES) ?: emptyArray())
            .map { FpsRange(it.lower, it.upper) }
        afModes = ch.get(CameraCharacteristics.CONTROL_AF_AVAILABLE_MODES)?.toList().orEmpty()

        try {
            mgr.openCamera(cameraId, object : CameraDevice.StateCallback() {
                override fun onOpened(camera: CameraDevice) {
                    if (closed) { camera.close(); return }
                    device = camera
                    createSession(targets)
                }

                override fun onDisconnected(camera: CameraDevice) {
                    camera.close()
                    if (!closed) onErrorCb("Camera disconnected")
                }

                override fun onError(camera: CameraDevice, error: Int) {
                    camera.close()
                    if (!closed) onErrorCb("Camera error code $error")
                }
            }, h)
        } catch (e: CameraAccessException) {
            onError("Cannot open camera: ${e.message}")
        } catch (e: SecurityException) {
            onError("Camera permission missing")
        }
    }

    private var ranges: List<FpsRange> = emptyList()

    /**
     * Replaces the capture session, e.g. when the preview Surface appears or disappears. [onApplied] runs
     * once the new session is in place (or cannot be), so a disappearing Surface can be waited for.
     */
    fun updateSurfaces(surfaces: List<Surface>, onError: (String) -> Unit, onApplied: () -> Unit) {
        onErrorCb = onError
        targets = surfaces
        val h = handler
        if (h == null || !h.post { if (!closed) createSession(surfaces, onApplied) else onApplied() }) onApplied()
    }

    private fun createSession(wanted: List<Surface>, onApplied: () -> Unit = {}) {
        val camera = device
        val h = handler
        if (camera == null || h == null) { onApplied(); return } // onOpened will use the latest targets
        // The preview's Surface may be gone already; the encoder's is ours and stays.
        val surfaces = wanted.take(1) + wanted.drop(1).filter { it.isValid }
        try { session?.stopRepeating() } catch (_: Exception) { }
        try { session?.close() } catch (_: Exception) { }
        session = null
        val failed = { reason: String ->
            if (surfaces.size > 1) createSession(surfaces.take(1), onApplied) // carry on without the preview
            else {
                onApplied()
                if (!closed) onErrorCb(reason)
            }
        }
        try {
            // The deprecated overload is the only one on API 26-27; fine on newer too.
            @Suppress("DEPRECATION")
            camera.createCaptureSession(surfaces, object : CameraCaptureSession.StateCallback() {
                override fun onConfigured(s: CameraCaptureSession) {
                    if (closed) { s.close(); onApplied(); return }
                    session = s
                    try {
                        val req = camera.createCaptureRequest(CameraDevice.TEMPLATE_RECORD)
                        surfaces.forEach { req.addTarget(it) }
                        CapsLogic.pickFpsRange(ranges, fps)?.let {
                            req.set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, Range(it.lower, it.upper))
                        }
                        if (CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_VIDEO in afModes) {
                            req.set(CaptureRequest.CONTROL_AF_MODE, CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_VIDEO)
                        }
                        s.setRepeatingRequest(req.build(), null, h)
                        onApplied()
                        onReadyCb()
                    } catch (e: Exception) {
                        failed("Camera request failed: ${e.message}")
                    }
                }

                override fun onConfigureFailed(s: CameraCaptureSession) {
                    failed("Camera session configuration failed")
                }
            }, h)
        } catch (e: Exception) {
            failed("Camera session failed: ${e.message}")
        }
    }

    fun close() {
        closed = true
        try { session?.stopRepeating() } catch (_: Exception) { }
        try { session?.close() } catch (_: Exception) { }
        try { device?.close() } catch (_: Exception) { }
        session = null
        device = null
        thread?.quitSafely()
        thread = null
        handler = null
    }
}
