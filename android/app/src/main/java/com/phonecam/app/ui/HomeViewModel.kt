package com.phonecam.app.ui

import androidx.lifecycle.ViewModel
import com.phonecam.engine.PhoneCamEngine

class HomeViewModel : ViewModel() {
    val status = PhoneCamEngine.state
    val pairing = PhoneCamEngine.pairingState
}
