plugins {
    alias(libs.plugins.android.application)
}

base.archivesName.set("android-sample")

val generatedPresets = layout.buildDirectory.dir("generated/sample/assets")
val syncPresets = tasks.register<Sync>("syncPresets") {
    from(rootDir.resolve("../../tools/site/demo/presets.json"))
    into(generatedPresets)
}

val generatedBanner = layout.buildDirectory.dir("generated/sample/res")
val drawWordmark = tasks.register("drawWordmark") {
    val source = rootDir.resolve("../../tools/site/branding/wordmark.json")
    val output = generatedBanner
    inputs.file(source)
    outputs.dir(output)
    doLast {
        val wordmark = groovy.json.JsonSlurper().parse(source) as Map<*, *>
        val width = wordmark["width"].toString().toDouble()
        val height = wordmark["height"].toString().toDouble()
        val drawnHeight = 44.0
        val drawable = output.get().file("drawable/tv_banner_wordmark.xml").asFile
        drawable.parentFile.mkdirs()
        drawable.writeText(
            """<vector xmlns:android="http://schemas.android.com/apk/res/android"
    android:width="${drawnHeight * width / height}dp"
    android:height="${drawnHeight}dp"
    android:viewportWidth="$width"
    android:viewportHeight="$height">
    <path android:fillColor="#F5F7FA" android:pathData="${wordmark["path"]}" />
</vector>
""",
        )
    }
}

android {
    namespace = "cat.lux.sample"
    compileSdk = providers.gradleProperty("lux.compileSdk").get().toInt()
    compileSdkExtension = providers.gradleProperty("lux.compileSdkExtension").get().toInt()

    defaultConfig {
        applicationId = "cat.lux.sample"
        minSdk = providers.gradleProperty("lux.minSdk").get().toInt()
        targetSdk = providers.gradleProperty("lux.targetSdk").get().toInt()
        versionCode = 1
        versionName = providers.gradleProperty("lux.version").get()
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }

    flavorDimensions += "device"
    productFlavors {
        create("mobile") {
            dimension = "device"
        }
        create("tv") {
            dimension = "device"
            applicationIdSuffix = ".tv"
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"))
            signingConfig = signingConfigs.getByName("debug")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    sourceSets.named("main") {
        assets.srcDir(generatedPresets.get().asFile)
    }
    sourceSets.named("tv") {
        res.srcDir(generatedBanner.get().asFile)
    }
    sourceSets.named("androidTest") {
        assets.srcDir(rootDir.resolve("../../build/android-conformance-assets"))
    }

    packaging {
        resources.excludes += "/META-INF/{AL2.0,LGPL2.1}"
    }
}

val generators = listOf(syncPresets, drawWordmark)
tasks.configureEach {
    if (generators.none { it.name == name } && !name.startsWith("clean")) {
        dependsOn(generators)
    }
}

dependencies {
    implementation(project(":compose"))
    implementation(libs.androidx.activity.compose)
    androidTestImplementation(libs.androidx.test.core)
    androidTestImplementation(libs.androidx.test.runner)
    androidTestImplementation(libs.androidx.test.ext.junit)
    androidTestImplementation(libs.junit)
}
