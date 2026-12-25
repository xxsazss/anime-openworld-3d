package com.animeworld.game

import android.app.Activity
import android.opengl.GLSurfaceView
import android.os.Bundle
import android.view.MotionEvent
import android.view.View
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.hypot

class MainActivity : Activity(), GLSurfaceView.Renderer {
    private lateinit var glView: GLSurfaceView
    private var startX = 0f
    private var startY = 0f
    private var active = false

    external fun nativeInit()
    external fun nativeResize(w: Int, h: Int)
    external fun nativeStep()
    external fun nativeSetInput(ix: Float, iz: Float)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.decorView.systemUiVisibility = (
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or
            View.SYSTEM_UI_FLAG_FULLSCREEN or
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
        )
        glView = GLSurfaceView(this).apply {
            setEGLContextClientVersion(3)
            setRenderer(this@MainActivity)
            renderMode = GLSurfaceView.RENDERMODE_CONTINUOUSLY
            setOnTouchListener { _, ev ->
                when (ev.actionMasked) {
                    MotionEvent.ACTION_DOWN -> {
                        startX = ev.x; startY = ev.y; active = true
                    }
                    MotionEvent.ACTION_MOVE -> if (active) {
                        val dx = ev.x - startX
                        val dy = ev.y - startY
                        val dist = hypot(dx, dy).coerceAtLeast(1f)
                        val mag = (dist / 120f).coerceAtMost(1f)
                        nativeSetInput((dx / dist) * mag, (dy / dist) * mag)
                    }
                    MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                        active = false; nativeSetInput(0f, 0f)
                    }
                }
                true
            }
        }
        setContentView(glView)
    }

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) = nativeInit()
    override fun onSurfaceChanged(gl: GL10?, w: Int, h: Int) = nativeResize(w, h)
    override fun onDrawFrame(gl: GL10?) = nativeStep()
    override fun onResume() { super.onResume(); glView.onResume() }
    override fun onPause() { super.onPause(); glView.onPause() }

    companion object {
        init { System.loadLibrary("anime_world") }
    }
}
