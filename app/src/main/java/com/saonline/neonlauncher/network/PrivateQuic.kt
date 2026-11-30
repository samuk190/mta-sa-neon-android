package com.saonline.neonlauncher.network

import android.util.Base64
import org.json.JSONObject
import java.io.ByteArrayInputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.KeyStore
import java.security.cert.CertificateFactory
import java.security.cert.X509Certificate
import javax.net.ssl.HttpsURLConnection
import javax.net.ssl.SSLContext
import javax.net.ssl.TrustManagerFactory

/**
 * QUIC through a server operator's own PKI. The official Neon Identity issuer does not enroll Android
 * installs, so a server that runs tools/quic/enroll_server.py answers on HTTPS (TCP 443) with the QUIC
 * port and issues the install certificate itself. Only the server CA embedded here is trusted for that
 * exchange and for the QUIC handshake, so a host that is not this operator's fails the probe and the
 * launcher keeps its classic connection.
 */
internal object PrivateQuic {
    /** Intent extra on EngineHostActivity: the QUIC dial uses the private CA and the private install certificate. */
    const val EXTRA_PRIVATE_QUIC = "sao_private_quic"

    /** Public certificate of the private server CA (tools/quic/make-pki.sh). Its key is never in the app. */
    const val SERVER_CA_PEM = """-----BEGIN CERTIFICATE-----
MIIBtDCCAVqgAwIBAgIUNkJ3h82lNSBQgSoPMfLgJVstt+IwCgYIKoZIzj0EAwIw
JjEkMCIGA1UEAwwbU0EgT25saW5lIFByaXZhdGUgU2VydmVyIENBMB4XDTI2MTEz
MDE4MjgwNFoXDTM2MTEyNzE4MjgwNFowJjEkMCIGA1UEAwwbU0EgT25saW5lIFBy
aXZhdGUgU2VydmVyIENBMFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEsy5tvkTS
fmRPXmrx34ExEgvLl/xqVZzgt4OydZCwitiy5PF4m7Q+yF3jwIfoiI7/ORv+ARI9
O5hiByxQ887RaaNmMGQwHQYDVR0OBBYEFFrnV2gFvEspIm+6G0bC4seRVqKnMB8G
A1UdIwQYMBaAFFrnV2gFvEspIm+6G0bC4seRVqKnMBIGA1UdEwEB/wQIMAYBAf8C
AQAwDgYDVR0PAQH/BAQDAgEGMAoGCCqGSM49BAMCA0gAMEUCIH9CMFzveA6ehKyy
FYcT67NT68jNz4EaJzg1BFDLCQeWAiEA7EA9MWyjXwDNyyFOy/8h2MKzRl8jm69Q
VuIPTWw4OMc=
-----END CERTIFICATE-----
"""

    private const val INFO_PATH = "/neon-quic/info"
    private const val ENROLL_PATH = "/neon-quic/enroll"
    private const val MAX_REPLY = 16 * 1024

    private val sslContext: SSLContext by lazy {
        val factory = CertificateFactory.getInstance("X.509")
        val ca = factory.generateCertificate(ByteArrayInputStream(SERVER_CA_PEM.toByteArray(Charsets.US_ASCII)))
        val store = KeyStore.getInstance(KeyStore.getDefaultType()).apply {
            load(null)
            setCertificateEntry("sao-private-server-ca", ca)
        }
        val trust = TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm()).apply { init(store) }
        SSLContext.getInstance("TLS").apply { init(null, trust.trustManagers, null) }
    }

    private fun connect(host: String, path: String): HttpsURLConnection {
        val url = URL("https", host, 443, path)
        return (url.openConnection() as HttpsURLConnection).apply {
            sslSocketFactory = sslContext.socketFactory
            hostnameVerifier = HttpsURLConnection.getDefaultHostnameVerifier()
            connectTimeout = 3_000
            readTimeout = 4_000
            useCaches = false
            instanceFollowRedirects = false
        }
    }

    private fun readBody(connection: HttpURLConnection, success: Int): JSONObject? {
        if (connection.responseCode != success) return null
        val bytes = connection.inputStream.use { it.readNBytesCapped(MAX_REPLY) } ?: return null
        return JSONObject(String(bytes, Charsets.UTF_8))
    }

    private fun java.io.InputStream.readNBytesCapped(limit: Int): ByteArray? {
        val out = java.io.ByteArrayOutputStream()
        val buffer = ByteArray(2048)
        while (true) {
            val count = read(buffer)
            if (count < 0) break
            if (out.size() + count > limit) return null
            out.write(buffer, 0, count)
        }
        return out.toByteArray()
    }

    /** The QUIC UDP port when this host runs the private enrollment service, otherwise null. Blocking. */
    fun discoverPort(host: String): Int? {
        val connection = try { connect(host, INFO_PATH) } catch (_: IOException) { return null }
        return try {
            val info = readBody(connection, 200) ?: return null
            if (info.optInt("version") != 1) return null
            info.optInt("quic_port").takeIf { it in 1..65535 }
        } catch (_: IOException) {
            null
        } catch (_: org.json.JSONException) {
            null
        } finally {
            connection.disconnect()
        }
    }

    /** Asks the host to certify [publicKey] (DER SubjectPublicKeyInfo, P-256). Blocking. */
    fun requestCertificate(host: String, publicKey: ByteArray): X509Certificate {
        val connection = connect(host, ENROLL_PATH)
        try {
            val body = JSONObject().put("public_key", Base64.encodeToString(publicKey, Base64.NO_WRAP))
                .toString().toByteArray(Charsets.UTF_8)
            connection.requestMethod = "POST"
            connection.doOutput = true
            connection.setRequestProperty("Content-Type", "application/json")
            connection.setFixedLengthStreamingMode(body.size)
            connection.outputStream.use { it.write(body) }
            val reply = try {
                readBody(connection, 201)
            } catch (_: org.json.JSONException) { null }
                ?: throw IOException("The server did not issue an install certificate (HTTP ${connection.responseCode}).")
            val pem = reply.optString("certificate_pem")
            return CertificateFactory.getInstance("X.509")
                .generateCertificate(ByteArrayInputStream(pem.toByteArray(Charsets.US_ASCII))) as X509Certificate
        } finally {
            connection.disconnect()
        }
    }
}
