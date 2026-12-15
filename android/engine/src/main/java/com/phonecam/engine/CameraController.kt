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
                    createSession(surfaces)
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

    /** Replaces the capture session, e.g. when the preview Surface appears or disappears. */
    fun updateSurfaces(surfaces: List<Surface>, onError: (String) -> Unit) {
        onErrorCb = onError
        val h = handler ?: return
        h.post { if (!closed) createSession(surfaces) }
    }

    private fun createSession(surfaces: List<Surface>) {
        val camera = device ?: return
        val h = handler ?: return
        try { session?.stopRepeating() } catch (_: Exception) { }
        try { session?.close() } catch (_: Exception) { }
        session = null
        try {
            // The deprecated overload is the only one on API 26-27; fine on newer too.
            @Suppress("DEPRECATION")
            camera.createCaptureSession(surfaces, object : CameraCaptureSession.StateCallback() {
                override fun onConfigured(s: CameraCaptureSession) {
                    if (closed) { s.close(); return }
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
                        onReadyCb()
                    } catch (e: Exception) {
                        onErrorCb("Camera request failed: ${e.message}")
                    }
                }

                override fun onConfigureFailed(s: CameraCaptureSession) {
                    onErrorCb("Camera session configuration failed")
                }
            }, h)
        } catch (e: Exception) {
            onErrorCb("Camera session failed: ${e.message}")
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
