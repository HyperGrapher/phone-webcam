package com.phonecam.engine

import expo.modules.kotlin.modules.Module
import expo.modules.kotlin.modules.ModuleDefinition

/**
 * M0 stub. Capture, encoding, crypto and the TCP server arrive in M1-M2.
 * Frames never cross the JS bridge (decision D8); JS only controls the engine.
 */
class PhoneCamEngineModule : Module() {
  override fun definition() = ModuleDefinition {
    Name("PhoneCamEngine")

    Constants("minSdk" to 26)

    Function("version") { "0.0.1-stub" }
  }
}
