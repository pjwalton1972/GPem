// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "uk.kilobyte.console"
    compileSdk = 36
    defaultConfig {
        applicationId = "uk.kilobyte.console"
        minSdk = 28
        targetSdk = 36
        versionCode = (System.getenv("GITHUB_RUN_NUMBER") ?: "1").toInt()
        versionName = "0.3.$versionCode"
        ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64") }
        externalNativeBuild { cmake { arguments += "-DCMAKE_BUILD_TYPE=Release" } }
    }
    // One fixed development key, so each build installs over the last and keeps its settings.
    // Not for the stores: a public release needs its own private key.
    signingConfigs {
        create("dev") {
            storeFile = rootProject.file("keystore/gpem-dev.jks")
            storePassword = "gpemdev"
            keyAlias = "gpem"
            keyPassword = "gpemdev"
        }
    }
    // The GP2X's libraries, menu and instruments: soft, hard, menu and timidity, at the top of the assets. And others' licences.
    sourceSets.getByName("main").assets.srcDirs(rootProject.file("gp2x/lib"), rootProject.file("gp2x/share"), rootProject.file("notices"))
    buildTypes {
        getByName("release") {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("dev")
        }
    }
    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }
}
