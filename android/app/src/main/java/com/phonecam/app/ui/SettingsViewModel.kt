package com.phonecam.app.ui

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.phonecam.engine.PhoneCamEngine
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

class SettingsViewModel(app: Application) : AndroidViewModel(app) {
    private val _diagnostics = MutableStateFlow("Reading camera and encoder…")
    val diagnostics: StateFlow<String> = _diagnostics.asStateFlow()

    init {
        viewModelScope.launch {
            _diagnostics.value = withContext(Dispatchers.Default) {
                try {
                    PhoneCamEngine.caps(getApplication()).diagnostics
                } catch (e: Exception) {
                    "Could not read capabilities: ${e.message}"
                }
            }
        }
    }
}
