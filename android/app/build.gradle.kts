plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "com.leisurelinux.uuplayer"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.leisurelinux.uuplayer"
        minSdk = 24
        targetSdk = 35
        versionCode = 5
        versionName = "26.1227.06"
        ndk {
            abiFilters += listOf("arm64-v8a")
        }
    }

    signingConfigs {
        create("release") {
            storeFile = file("uu-release.jks")
            // Load passwords from environment variables or Gradle properties
            storePassword = System.getenv("KEYSTORE_PASSWORD") ?: 
                          project.findProperty("KEYSTORE_PASSWORD") as String? ?: ""
            keyAlias = "uuplayer"
            keyPassword = System.getenv("KEYSTORE_PASSWORD") ?: 
                         project.findProperty("KEYSTORE_PASSWORD") as String? ?: ""
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("release")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions {
        jvmTarget = "17"
    }
}

dependencies {
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.appcompat:appcompat:1.7.0")
}
