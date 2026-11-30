package com.saonline.neonlauncher.ui

import android.content.Intent
import android.graphics.BitmapFactory
import android.os.Bundle
import android.util.Log
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.core.view.updatePadding
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.lifecycleScope
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import com.saonline.neonlauncher.BuildConfig
import com.saonline.neonlauncher.R
import com.saonline.neonlauncher.databinding.ActivityMainBinding
import com.saonline.neonlauncher.game.EngineHostActivity
import com.saonline.neonlauncher.network.AndroidInstallCredential
import com.saonline.neonlauncher.network.PrivateQuic
import com.saonline.neonlauncher.network.JoinProtocolSettings
import com.saonline.neonlauncher.network.NetcModuleStore
import com.saonline.neonlauncher.network.PcNetworkSettings
import com.saonline.neonlauncher.network.ServerReleaseSettings
import com.saonline.neonlauncher.game.EngineDiagnostics
import com.saonline.neonlauncher.game.GameActivity
import com.saonline.neonlauncher.network.ServerInfo
import com.saonline.neonlauncher.utils.PreferencesManager
import com.saonline.neonlauncher.utils.NativeAssetBridge
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

class MainActivity : AppCompatActivity() {

    private lateinit var binding: ActivityMainBinding
    private enum class Tab(val tag: String) { SERVERS("tab_servers"), FILES("tab_files"), SETTINGS("tab_settings") }
    private var selectedTab = Tab.SERVERS
    internal val launcherWallpaper get() = binding.wallpaper.drawable
    internal val isTransferringGameFiles get() = gameFilesModel.isTransferring
    private val gameFilesModel by lazy { ViewModelProvider(this)[GameFilesModel::class.java] }

    private var checkingGameAssets = false
    private val game = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
        if (result.data?.getBooleanExtra(EngineHostActivity.EXTRA_GAME_ASSETS_REQUIRED, false) == true) {
            showGameAssetsSetup()
        }
    }

    // netc.dll import (NetcSourceDialog): the system file picker reports here.
    // The pending build survives a recreate (saved state), so a file picked
    // while the activity was rebuilt is still imported.
    private var netcPickCallback: ((android.net.Uri?) -> Unit)? = null
    private var netcPickBuild: String? = null
    private val netcPicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        val callback = netcPickCallback
        val buildId = netcPickBuild
        netcPickCallback = null
        netcPickBuild = null
        if (callback != null) return@registerForActivityResult callback(uri)
        val build = PcNetworkSettings.NetcBuild.values().firstOrNull { it.id == buildId }
        if (uri == null || build == null) return@registerForActivityResult
        lifecycleScope.launch {
            val error = withContext(Dispatchers.IO) {
                try {
                    NetcModuleStore.importFrom(applicationContext, build, uri)
                    null
                } catch (e: java.io.IOException) {
                    e.message ?: e.javaClass.simpleName
                }
            }
            Toast.makeText(this@MainActivity,
                if (error == null) getString(R.string.pc_network_installed) else getString(R.string.pc_network_import_failed, error),
                Toast.LENGTH_LONG).show()
        }
    }

    fun pickNetcFile(build: PcNetworkSettings.NetcBuild, callback: (android.net.Uri?) -> Unit) {
        netcPickCallback?.invoke(null)
        netcPickCallback = callback
        netcPickBuild = build.id
        // DLLs have no reliable MIME type across file providers.
        netcPicker.launch(arrayOf("application/x-msdownload", "application/octet-stream", "*/*"))
    }

    override fun onResume() {
        super.onResume()
        FullscreenWindows.apply(window, binding.root)
        EngineDiagnostics.checkForFailure(this)
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            FullscreenWindows.apply(window, binding.root)
            EngineDiagnostics.checkForFailure(this)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        // The old rail stored a removed FavoritesFragment in the fragment-manager snapshot.
        val state = savedInstanceState?.takeUnless { it.containsKey("launcher_nav_item") }
        super.onCreate(state)
        netcPickBuild = savedInstanceState?.getString(STATE_NETC_PICK_BUILD)
        WindowCompat.setDecorFitsSystemWindows(window, false)
        binding = ActivityMainBinding.inflate(layoutInflater)
        setContentView(binding.root)
        lifecycleScope.launch {
            try {
                val certificate = AndroidInstallCredential.enroll(applicationContext)
                if (certificate == null) Log.i("NeonIdentity", "The issuer has not enabled Android install enrollment.")
                else Log.i("NeonIdentity", "Android install credential ready.")
            } catch (cancelled: kotlinx.coroutines.CancellationException) {
                throw cancelled
            } catch (error: Exception) {
                Log.w("NeonIdentity", "Android install enrollment unavailable (${error.javaClass.simpleName}).")
            }
        }

        title = BuildConfig.LAUNCHER_TITLE
        applyWindowInsets()
        lifecycleScope.launch {
            val wallpaper = withContext(Dispatchers.IO) {
                assets.open("MTA/cgui/images/loadscreens/loadsc4.jpg").use { BitmapFactory.decodeStream(it) }
            }
            binding.wallpaper.setImageBitmap(wallpaper)
        }
        setupNavigation(state)
        gameFilesModel.transferState.observe(this) {
            val settings = supportFragmentManager.findFragmentByTag(Tab.SETTINGS.tag) as? SettingsFragment
            if (selectedTab == Tab.SETTINGS && !isTransferringGameFiles) settings?.updateEngineTestButton()
        }
        binding.quickConnect.setOnClickListener {
            showTab(Tab.SERVERS)
            val browser = supportFragmentManager.findFragmentByTag(Tab.SERVERS.tag) as ServerBrowserFragment
            browser.openAddressDialog(quick = true)
        }
        binding.quit.setOnClickListener { finish() }
    }

    override fun onSaveInstanceState(outState: Bundle) {
        outState.putString("launcher_tab", selectedTab.tag)
        netcPickBuild?.let { outState.putString(STATE_NETC_PICK_BUILD, it) }
        super.onSaveInstanceState(outState)
    }

    private fun applyWindowInsets() {
        FullscreenWindows.apply(window, binding.root)
        ViewCompat.setOnApplyWindowInsetsListener(binding.rootLayout) { _, insets ->
            val cutout = insets.getInsets(WindowInsetsCompat.Type.displayCutout())
            val ime = insets.getInsets(WindowInsetsCompat.Type.ime())
            // Keep the wallpaper edge-to-edge across cutouts; inset only interactive foreground containers.
            binding.fragmentContainer.updatePadding(top = cutout.top)
            binding.dock.updatePadding(
                left = cutout.left,
                right = cutout.right,
                bottom = maxOf(cutout.bottom, ime.bottom)
            )
            insets
        }
        ViewCompat.requestApplyInsets(binding.rootLayout)
    }

    private fun setupNavigation(saved: Bundle?) {
        binding.navServers.setOnClickListener { showTab(Tab.SERVERS) }
        binding.navFiles.setOnClickListener { showTab(Tab.FILES) }
        binding.navSettings.setOnClickListener { showTab(Tab.SETTINGS) }
        val restored = Tab.values().firstOrNull { it.tag == saved?.getString("launcher_tab") }
        showTab(restored ?: if (saved?.getBoolean("settings_open") == true) Tab.SETTINGS else Tab.SERVERS)
    }

    private fun showTab(tab: Tab) {
        if (tab != selectedTab) {
            currentFocus?.clearFocus()
            WindowCompat.getInsetsController(window, binding.root).hide(WindowInsetsCompat.Type.ime())
        }
        selectedTab = tab
        binding.navServers.isSelected = tab == Tab.SERVERS
        binding.navFiles.isSelected = tab == Tab.FILES
        binding.navSettings.isSelected = tab == Tab.SETTINGS
        val fm = supportFragmentManager
        val transaction = fm.beginTransaction().setReorderingAllowed(true)
        for (other in Tab.values().filter { it != tab }) {
            fm.findFragmentByTag(other.tag)?.let { transaction.hide(it).setMaxLifecycle(it, Lifecycle.State.STARTED) }
        }
        val screen = fm.findFragmentByTag(tab.tag) ?: when (tab) {
            Tab.SERVERS -> ServerBrowserFragment()
            Tab.FILES -> GameFilesFragment()
            Tab.SETTINGS -> SettingsFragment()
        }.also { transaction.add(R.id.fragmentContainer, it, tab.tag) }
        transaction.show(screen).setMaxLifecycle(screen, Lifecycle.State.RESUMED).commitNow()
    }

    internal fun openGameFilesForTransfer() {
        showTab(Tab.FILES)
        (supportFragmentManager.findFragmentByTag(Tab.FILES.tag) as GameFilesFragment).requestTransfer()
    }

    /**
     * Opens the real GTA activity. That host draws the world and the MobileSA
     * touch controls. The blank GameActivity surface only pumped the network.
     */
    fun launchGame(server: ServerInfo) {
        if (checkingGameAssets) return
        checkingGameAssets = true
        lifecycleScope.launch {
            try {
                val netcBuild = PcNetworkSettings.buildFor(server)
                // Every server is probed for its private QUIC listener, whatever entry was selected and whether or not
                // its ASE reply carries android=1. The probe is one HTTPS request pinned to the embedded server CA, so
                // only a World RPG host answers it; any other host fails fast (3 s connect, 4 s read) and the classic
                // path below stays. Gating it on the badge sent the phone down the RakNet route, where the join times
                // out, whenever a restarted server briefly lost the badge.
                val privateQuic = withContext(Dispatchers.IO) { privateQuicFor(server) }
                val pcNetwork = privateQuic == null && PcNetworkSettings.isEnabled(this@MainActivity, server.ip, server.port)
                // An empty path means the normal transport. The join dialog made
                // sure the module exists; a bundled copy is installed here.
                val netcPath = if (!pcNetwork) "" else withContext(Dispatchers.IO) {
                    NetcModuleStore.resolve(applicationContext, netcBuild)?.absolutePath
                }
                if (netcPath == null) {
                    Toast.makeText(this@MainActivity, R.string.pc_network_source_title, Toast.LENGTH_LONG).show()
                    return@launch
                }
                val ready = withContext(Dispatchers.IO) {
                    EngineHostActivity.findReadyGameDirectory(applicationContext, NativeAssetBridge(applicationContext)) != null
                }
                if (isFinishing || !lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)) return@launch
                if (!ready) {
                    showGameAssetsSetup()
                    return@launch
                }
                game.launch(Intent(this@MainActivity, EngineHostActivity::class.java).apply {
                    // QUIC dials quic://host and the listener's own UDP port; the settings below stay keyed by the classic endpoint.
                    putExtra(GameActivity.EXTRA_SERVER_IP, privateQuic?.let { "quic://" + it.host } ?: server.ip)
                    putExtra(GameActivity.EXTRA_SERVER_PORT, privateQuic?.port ?: server.port)
                    putExtra(PrivateQuic.EXTRA_PRIVATE_QUIC, privateQuic != null)
                    putExtra(GameActivity.EXTRA_SERVER_NAME, server.name)
                    putExtra(JoinProtocolSettings.EXTRA_JOIN_PROFILE, JoinProtocolSettings.read(this@MainActivity, server.ip, server.port))
                    putExtra(PcNetworkSettings.EXTRA_NETC_PATH, netcPath)
                    putExtra(PcNetworkSettings.EXTRA_NETC_BUILD, netcBuild.id)
                    putExtra(PcNetworkSettings.EXTRA_PRODUCT_VERSION, PcNetworkSettings.productVersionFor(server))
                    putExtra(ServerReleaseSettings.EXTRA_RELEASE, ServerReleaseSettings.read(this@MainActivity, server.ip, server.port))
                })
                PreferencesManager(this@MainActivity).rememberServer(server.getKey())
            } finally {
                checkingGameAssets = false
            }
        }
    }

    private class PrivateQuicTarget(val host: String, val port: Int)

    /**
     * The private QUIC endpoint of [server] with an install certificate ready, or null to keep the classic route.
     * Runs off the main thread: the probe is one HTTPS request on TCP 443 pinned to the embedded server CA.
     */
    private suspend fun privateQuicFor(server: ServerInfo): PrivateQuicTarget? {
        val explicit = server.ip.startsWith("quic://")
        val host = server.ip.removePrefix("quic://")
        return try {
            val discovered = PrivateQuic.discoverPort(host) ?: return null
            AndroidInstallCredential.enrollPrivate(applicationContext, host)
            Log.i("PrivateQuic", "Using QUIC at $host:${if (explicit) server.port else discovered}")
            PrivateQuicTarget(host, if (explicit) server.port else discovered)
        } catch (cancelled: kotlinx.coroutines.CancellationException) {
            throw cancelled
        } catch (error: Exception) {
            Log.w("PrivateQuic", "Private QUIC unavailable for $host (${error.javaClass.simpleName}: ${error.message}); using the classic route.")
            null
        }
    }

    internal fun showGameAssetsSetup() {
        MaterialAlertDialogBuilder(this)
            .setTitle(R.string.game_setup_title)
            .setMessage(R.string.game_setup_message)
            .setNegativeButton(R.string.cancel, null)
            .setPositiveButton(R.string.sync_assets) { _, _ ->
                openGameFilesForTransfer()
            }
            .show()
    }

    private companion object {
        const val STATE_NETC_PICK_BUILD = "netc_pick_build"
    }
}
