import java.io.File
import java.util.Properties
import org.gradle.api.DefaultTask
import org.gradle.api.file.DirectoryProperty
import org.gradle.api.file.RegularFileProperty
import org.gradle.api.provider.Property
import org.gradle.api.tasks.Input
import org.gradle.api.tasks.InputFile
import org.gradle.api.tasks.OutputDirectory
import org.gradle.api.tasks.TaskAction

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

val repoRoot: File = rootProject.projectDir.parentFile.parentFile
val keystorePropertiesFile: File =
    System.getenv("IJPD_KEYSTORE_PROPERTIES")?.let { File(it) }
        ?: File(System.getProperty("user.home"), ".config/instantjpdict/keystore.properties")

val releaseKeystore: Properties? =
    if (keystorePropertiesFile.isFile) Properties().apply {
        keystorePropertiesFile.reader().use { load(it) }
    } else null

val releaseSigningConfig: String = if (releaseKeystore != null) "release" else "debug"

val headTag: String = runCatching {
    providers.exec {
        commandLine("git", "describe", "--tags", "--exact-match", "HEAD")
        workingDir(repoRoot)
        isIgnoreExitValue = true
    }.standardOutput.asText.get().trim()
}.getOrDefault("")

val explicitDev = providers.gradleProperty("dev").isPresent
val explicitTagged = providers.gradleProperty("tagged").isPresent
val taggedBuild = when {
    explicitDev -> false
    explicitTagged -> true
    else -> headTag.isNotEmpty()
}

abstract class GenerateShortcutsXml : DefaultTask() {
    @get:Input
    abstract val applicationId: Property<String>

    @get:InputFile
    abstract val template: RegularFileProperty

    @get:OutputDirectory
    abstract val outputDir: DirectoryProperty

    @TaskAction
    fun generate() {
        val outDir = outputDir.get().asFile.resolve("xml").apply { mkdirs() }
        outDir.resolve("shortcuts.xml").writeText(
            template.get().asFile.readText(Charsets.UTF_8)
                .replace("\${applicationId}", applicationId.get()),
            Charsets.UTF_8,
        )
    }
}

abstract class CopyNoticesTask : DefaultTask() {
    @get:InputFile
    abstract val source: RegularFileProperty

    @get:OutputDirectory
    abstract val outputDir: DirectoryProperty

    @TaskAction
    fun copy() {
        val out = outputDir.get().asFile.apply { mkdirs() }
        source.get().asFile.copyTo(File(out, "NOTICES.md"), overwrite = true)
    }
}

val copyNotices = tasks.register<CopyNoticesTask>("copyNotices") {
    source.set(File(repoRoot, "NOTICES.md"))
    outputDir.set(layout.buildDirectory.dir("generated/bjAssets"))
}

val buildBloodCdylib = tasks.register<Exec>("buildBloodCdylib") {
    workingDir = repoRoot
    val out = layout.projectDirectory.file("src/main/jniLibs/arm64-v8a/libbjpdict.so").asFile
    val sdk = System.getenv("ANDROID_HOME") ?: System.getenv("ANDROID_SDK_ROOT")
    val ndk = System.getenv("ANDROID_NDK_HOME") ?: sdk?.let { "$it/ndk/28.2.13676358" }
    if (ndk != null) environment("ANDROID_NDK_HOME", ndk)
    if (sdk != null) environment("ANDROID_HOME", sdk)
    environment.remove("BLOOD_CC")
    commandLine(
        "blood", "build", "jp.android.main",
        "--emit", "cdylib", "--target", "android-arm64",
        "-o", out.absolutePath,
    )
    onlyIf { !project.hasProperty("skipBloodBuild") }
    outputs.file(out)
}

android {
    namespace = "com.holopengin.instantjpdict"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.holopengin.instantjpdict"
        minSdk = 30
        targetSdk = 35
        versionCode = 16
        versionName = "1.0.0-rc16"
        manifestPlaceholders["appLabel"] = "InstantJPDict"
        ndk { abiFilters.add("arm64-v8a") }
    }

    signingConfigs {
        if (releaseKeystore != null) {
            create("release") {
                storeFile = File(releaseKeystore.getProperty("storeFile"))
                storeType = releaseKeystore.getProperty("storeType") ?: "PKCS12"
                storePassword = releaseKeystore.getProperty("storePassword")
                keyAlias = releaseKeystore.getProperty("keyAlias")
                keyPassword = releaseKeystore.getProperty("keyPassword")
            }
        }
    }

    buildTypes {
        debug {
            applicationIdSuffix = ".debug"
            versionNameSuffix = "-debug"
            manifestPlaceholders["appLabel"] = "InstantJPDict Debug"
        }
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            if (!taggedBuild) {
                applicationIdSuffix = ".dev"
                versionNameSuffix = "-dev"
                manifestPlaceholders["appLabel"] = "InstantJPDict Dev"
            }
            signingConfig = signingConfigs.getByName(releaseSigningConfig)
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro",
            )
        }
    }

    sourceSets {
        getByName("main") {
            java.srcDirs("src/main/java")
            assets.srcDirs(repoRoot.resolve("assets"))
            jniLibs.srcDirs("src/main/jniLibs")
        }
    }

    androidResources {
        noCompress += "ttf"
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_21
        targetCompatibility = JavaVersion.VERSION_21
    }
    kotlinOptions {
        jvmTarget = "21"
    }
    packaging {
        jniLibs {
            useLegacyPackaging = false
            if (providers.gradleProperty("keepNativeDebugSymbols").isPresent) {
                keepDebugSymbols += "*/arm64-v8a/*.so"
            }
        }
    }
}

tasks.named("preBuild") {
    dependsOn(buildBloodCdylib)
}

androidComponents {
    onVariants { variant ->
        val generateShortcuts = tasks.register<GenerateShortcutsXml>(
            "generate${variant.name.replaceFirstChar(Char::uppercaseChar)}Shortcuts"
        ) {
            applicationId.set(variant.applicationId)
            template.set(layout.projectDirectory.file("shortcuts.xml.template"))
            outputDir.set(layout.buildDirectory.dir("generated/shortcuts/${variant.name}"))
        }
        variant.sources.res?.addGeneratedSourceDirectory(
            generateShortcuts, GenerateShortcutsXml::outputDir
        )
        variant.sources.assets?.addGeneratedSourceDirectory(
            copyNotices, CopyNoticesTask::outputDir
        )
    }
}

dependencies {
}
