package com.phonecam.app

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import com.phonecam.app.ui.PhoneCamApp
import com.phonecam.app.ui.PhoneCamTheme
import com.phonecam.engine.PhoneCamEngine

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        PhoneCamEngine.initialize(this)
        enableEdgeToEdge()
        setContent { PhoneCamTheme { PhoneCamApp() } }
    }
}
