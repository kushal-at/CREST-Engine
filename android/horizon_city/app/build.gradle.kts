plugins {
    id("com.android.application")
}

val crestRootDir = rootProject.projectDir.parentFile.parentFile

android {
    namespace = "com.crest.horizoncity"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.crest.horizoncity"
        minSdk = 26
        targetSdk = 35
        versionCode = 1
        versionName = "0.1.0"

        ndk {
            abiFilters += listOf("arm64-v8a", "x86_64")
        }

        externalNativeBuild {
            cmake {
                arguments += listOf(
                    "-DANDROID_STL=c++_shared",
                    "-DMATRIX_BUILD_TESTS=OFF",
                    "-DMATRIX_BUILD_BENCHMARKS=OFF",
                    "-DMATRIX_WARNINGS_AS_ERRORS=OFF"
                )
                targets += listOf("crest_horizon_city")
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
        }
        debug {
            isJniDebuggable = true
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    externalNativeBuild {
        cmake {
            path = File(crestRootDir, "CMakeLists.txt")
            version = "3.24.0+"
        }
    }

    packaging {
        jniLibs {
            pickFirsts += listOf("**/libc++_shared.so")
        }
    }
}

tasks.register<Copy>("syncHorizonHudAssets") {
    from(File(crestRootDir, "examples/horizon_city/horizon_hud.matrixpack"))
    into(layout.projectDirectory.dir("src/main/assets"))
}

tasks.matching { it.name.startsWith("merge") && it.name.endsWith("Assets") }.configureEach {
    dependsOn("syncHorizonHudAssets")
}
