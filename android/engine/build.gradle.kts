plugins {
    alias(libs.plugins.android.library)
}

android {
    namespace = "com.phonecam.engine"
    compileSdk {
        version = release(37) { minorApiLevel = 1 }
    }

    defaultConfig {
        minSdk = 26
        consumerProguardFiles("consumer-rules.pro")
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    testOptions {
        unitTests.all {
            // Shared protocol vectors live at <repo>/protocol/vectors (see protocol/spec.md).
            it.systemProperty("phonecam.vectors", rootProject.file("../protocol/vectors").absolutePath)
        }
    }
    lint {
        abortOnError = true
        warningsAsErrors = false
    }
}


dependencies {
    implementation(libs.androidx.core.ktx)
    implementation(libs.kotlinx.coroutines.android)

    testImplementation(libs.junit)
    // Real org.json: Android's copy is a stub in host-side unit tests.
    testImplementation(libs.org.json)
}
