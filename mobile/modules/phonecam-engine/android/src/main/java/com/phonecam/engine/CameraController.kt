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

    @SuppressLint("MissingPermission") // the JS layer requests CAMERA before start
    fun open(
        cameraId: String,
        surfaces: List<Surface>,
        fps: Int,
        onReady: () -> Unit,
        onError: (String) -> Unit,
    ) {
        val t = HandlerThread("phonecam-camera").also { it.start() }
        thread = t
        val h = Handler(t.looper)
        handler = h
        val mgr = context.getSystemService(Context.CAMERA_SERVICE) as CameraManager
        val ch = mgr.getCameraCharacteristics(cameraId)
        val ranges = (ch.get(CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES) ?: emptyArray())
            .map { FpsRange(it.lower, it.upper) }
        val range = CapsLogic.pickFpsRange(ranges, fps)
        val afModes = ch.get(CameraCharacteristics.CONTROL_AF_AVAILABLE_MODES)?.toList().orEmpty()

        try {
            mgr.openCamera(cameraId, object : CameraDevice.StateCallback() {
                override fun onOpened(camera: CameraDevice) {
                    if (closed) { camera.close(); return }
                    device = camera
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
                                    if (range != null) {
                                        req.set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, Range(range.lower, range.upper))
                                    }
                                    if (CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_VIDEO in afModes) {
                                        req.set(CaptureRequest.CONTROL_AF_MODE, CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_VIDEO)
                                    }
                                    s.setRepeatingRequest(req.build(), null, h)
                                    onReady()
                                } catch (e: Exception) {
                                    onError("Camera request failed: ${e.message}")
                                }
                            }

                            override fun onConfigureFailed(s: CameraCaptureSession) {
                                onError("Camera session configuration failed")
                            }
                        }, h)
                    } catch (e: Exception) {
                        onError("Camera session failed: ${e.message}")
                    }
                }

                override fun onDisconnected(camera: CameraDevice) {
                    camera.close()
                    if (!closed) onError("Camera disconnected")
                }

                override fun onError(camera: CameraDevice, error: Int) {
                    camera.close()
                    if (!closed) onError("Camera error code $error")
                }
            }, h)
        } catch (e: CameraAccessException) {
            onError("Cannot open camera: ${e.message}")
        } catch (e: SecurityException) {
            onError("Camera permission missing")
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
