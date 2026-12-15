package com.phonecam.app.ui

import androidx.compose.runtime.Composable
import androidx.navigation.compose.NavHost
import androidx.navigation.compose.composable
import androidx.navigation.compose.rememberNavController

object Routes {
    const val HOME = "home"
    const val STREAM = "stream"
    const val SETTINGS = "settings"
}

@Composable
fun PhoneCamApp() {
    val nav = rememberNavController()
    NavHost(navController = nav, startDestination = Routes.HOME) {
        composable(Routes.HOME) {
            HomeScreen(onStream = { nav.navigate(Routes.STREAM) }, onSettings = { nav.navigate(Routes.SETTINGS) })
        }
        composable(Routes.STREAM) { StreamScreen(onBack = { nav.popBackStack() }) }
        composable(Routes.SETTINGS) { SettingsScreen(onBack = { nav.popBackStack() }) }
    }
}
