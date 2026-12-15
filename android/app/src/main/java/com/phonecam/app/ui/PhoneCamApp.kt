package com.phonecam.app.ui

import androidx.compose.runtime.Composable
import androidx.navigation.compose.NavHost
import androidx.navigation.compose.composable
import androidx.navigation.compose.rememberNavController

object Routes {
    const val HOME = "home"
    const val STREAM = "stream"
    const val SETTINGS = "settings"
    const val PAIR = "pair"
}

@Composable
fun PhoneCamApp() {
    val nav = rememberNavController()
    NavHost(navController = nav, startDestination = Routes.HOME) {
        composable(Routes.HOME) {
            HomeScreen(
                onStream = { nav.navigate(Routes.STREAM) },
                onSettings = { nav.navigate(Routes.SETTINGS) },
                onPair = { nav.navigate(Routes.PAIR) },
            )
        }
        composable(Routes.STREAM) { StreamScreen(onBack = { nav.popBackStack() }, onPair = { nav.navigate(Routes.PAIR) }) }
        composable(Routes.PAIR) { PairScreen(onDone = { nav.popBackStack() }) }
        composable(Routes.SETTINGS) { SettingsScreen(onBack = { nav.popBackStack() }) }
    }
}
