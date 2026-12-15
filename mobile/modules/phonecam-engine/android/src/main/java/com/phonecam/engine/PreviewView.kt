package com.phonecam.engine

import android.content.Context
import android.graphics.SurfaceTexture
import android.view.TextureView
import expo.modules.kotlin.AppContext
import expo.modules.kotlin.views.ExpoView

/** Holds the preview SurfaceTexture so the engine can add it as a second camera target. */
object PreviewRegistry {
    @Volatile var texture: SurfaceTexture? = null
}

/** Small live preview. Shows the encoder's own (sensor-oriented, landscape) picture, unrotated. */
class PreviewView(context: Context, appContext: AppContext) : ExpoView(context, appContext) {
    private val textureView = TextureView(context).apply {
        layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT)
        surfaceTextureListener = object : TextureView.SurfaceTextureListener {
            override fun onSurfaceTextureAvailable(st: SurfaceTexture, w: Int, h: Int) { PreviewRegistry.texture = st }
            override fun onSurfaceTextureSizeChanged(st: SurfaceTexture, w: Int, h: Int) = Unit
            override fun onSurfaceTextureDestroyed(st: SurfaceTexture): Boolean {
                if (PreviewRegistry.texture === st) PreviewRegistry.texture = null
                return true
            }
            override fun onSurfaceTextureUpdated(st: SurfaceTexture) = Unit
        }
    }

    init {
        addView(textureView)
    }
}
