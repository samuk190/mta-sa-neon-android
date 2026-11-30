package com.saonline.neonlauncher.network;

import java.io.ByteArrayOutputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.SocketTimeoutException;
import java.net.URL;
import java.net.UnknownHostException;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Android HTTPS transport bridge called from native C++ ({@code HttpDownloader} and {@code RemoteCalls}).
 * Uses the platform {@link HttpURLConnection} stack for TLS 1.3, SNI, system CA roots, and keep-alive pooling.
 */
public final class NativeHttpBridge {
    private static final int MAX_DOWNLOAD_REDIRECTS = 5;
    private static final int MAX_FETCH_BODY_BYTES = 4 * 1024 * 1024;
    private static final int CHUNK_BYTES = 16 * 1024;

    // Curl-compatible error codes matching RemoteCalls.cpp.
    private static final int ERR_URL_MALFORMAT = 3;
    private static final int ERR_COULDNT_RESOLVE_HOST = 6;
    private static final int ERR_COULDNT_CONNECT = 7;
    private static final int ERR_WRITE_ERROR = 23;
    private static final int ERR_TIMEOUT = 28;
    private static final int ERR_RECV_ERROR = 56;

    private NativeHttpBridge() {}

    private static native void nativeNoteHttpDownloadProgress(int deltaBytes);
    private static native boolean nativeIsDownloadCancelled();

    /**
     * Streams an HTTP/HTTPS resource file directly to {@code destPath}, following up to 5 redirects
     * (including http -> https). Calls {@link #nativeNoteHttpDownloadProgress(int)} per chunk so the
     * native transfer box updates live.
     *
     * @return String[2]: {@code [statusCodeString, errorOrEmpty]}.
     */
    public static String[] downloadToFile(String urlStr, String destPath, int timeoutMs) {
        if (urlStr == null || urlStr.isEmpty() || destPath == null || destPath.isEmpty()) {
            return new String[] {"0", "invalid arguments"};
        }
        int status = 0;
        String currentUrl = urlStr;
        for (int redirect = 0; redirect <= MAX_DOWNLOAD_REDIRECTS; redirect++) {
            if (nativeIsDownloadCancelled()) {
                return new String[] {"0", "cancelled"};
            }
            HttpURLConnection conn = null;
            try {
                URL url = new URL(currentUrl);
                String proto = url.getProtocol();
                if (!"http".equalsIgnoreCase(proto) && !"https".equalsIgnoreCase(proto)) {
                    return new String[] {"0", "unsupported redirect scheme"};
                }
                conn = (HttpURLConnection) url.openConnection();
                conn.setInstanceFollowRedirects(false);
                conn.setConnectTimeout(timeoutMs > 0 ? timeoutMs : 20_000);
                conn.setReadTimeout(timeoutMs > 0 ? timeoutMs : 20_000);
                conn.setRequestMethod("GET");
                conn.setRequestProperty("User-Agent", "MTAMobile/1.0");
                conn.setRequestProperty("Accept", "*/*");
                conn.setRequestProperty("Accept-Encoding", "identity");

                status = conn.getResponseCode();
                if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
                    String location = conn.getHeaderField("Location");
                    if (location == null || location.trim().isEmpty()) {
                        return new String[] {String.valueOf(status), "HTTP " + status};
                    }
                    if (redirect == MAX_DOWNLOAD_REDIRECTS) {
                        return new String[] {String.valueOf(status), "too many redirects"};
                    }
                    URL nextUrl = new URL(url, location.trim());
                    String nextProto = nextUrl.getProtocol();
                    if (!"http".equalsIgnoreCase(nextProto) && !"https".equalsIgnoreCase(nextProto)) {
                        return new String[] {"0", "unsupported redirect scheme"};
                    }
                    if ("https".equalsIgnoreCase(proto) && !"https".equalsIgnoreCase(nextProto)) {
                        return new String[] {"0", "insecure redirect"};
                    }
                    currentUrl = nextUrl.toString();
                    continue;
                }
                if (status != 200) {
                    String location = conn.getHeaderField("Location");
                    String msg = "HTTP " + status
                            + (location != null && !location.isEmpty() ? " (Location: " + location + ")" : "");
                    return new String[] {String.valueOf(status), msg};
                }

                long declaredLength = conn.getContentLengthLong();
                long totalRead = 0;
                byte[] buf = new byte[CHUNK_BYTES];
                try (InputStream in = conn.getInputStream();
                     FileOutputStream out = new FileOutputStream(destPath)) {
                    int n;
                    while ((n = in.read(buf)) != -1) {
                        if (nativeIsDownloadCancelled()) {
                            return new String[] {"0", "cancelled"};
                        }
                        if (n == 0) continue;
                        out.write(buf, 0, n);
                        totalRead += n;
                        nativeNoteHttpDownloadProgress(n);
                    }
                    out.flush();
                    out.getFD().sync();
                }
                if (declaredLength >= 0 && totalRead != declaredLength) {
                    return new String[] {"200", "short body"};
                }
                return new String[] {"200", ""};
            } catch (SocketTimeoutException e) {
                return new String[] {String.valueOf(status), "timeout"};
            } catch (UnknownHostException e) {
                String msg = e.getMessage();
                return new String[] {"0", "resolve: " + (msg != null && !msg.isEmpty() ? msg : "unknown host")};
            } catch (IOException e) {
                String msg = e.getMessage();
                if (msg == null || msg.isEmpty()) msg = e.getClass().getSimpleName();
                String prefix = status == 200 ? "recv: " : "connect: ";
                return new String[] {String.valueOf(status), prefix + msg};
            } catch (IllegalArgumentException e) {
                return new String[] {"0", "bad redirect URL"};
            } finally {
                if (conn != null) conn.disconnect();
            }
        }
        return new String[] {String.valueOf(status), "too many redirects"};
    }

    /**
     * Executes a single HTTP/HTTPS hop for Lua {@code fetchRemote} without automatic redirect following
     * so {@code RemoteCalls.cpp} controls redirect count, method changes, and cross-origin auth stripping.
     *
     * @return Object[5]: {@code [Integer transportCode, Integer httpStatus, String location, String headersBlock, byte[] body]}.
     */
    public static Object[] fetchHop(
            String urlStr,
            String method,
            String[] headerNames,
            String[] headerValues,
            byte[] body,
            int timeoutMs) {
        if (urlStr == null || urlStr.isEmpty()) {
            return new Object[] {ERR_URL_MALFORMAT, 0, "", "", new byte[0]};
        }
        HttpURLConnection conn = null;
        try {
            URL url = new URL(urlStr);
            conn = (HttpURLConnection) url.openConnection();
            conn.setInstanceFollowRedirects(false);
            int timeout = timeoutMs > 0 ? timeoutMs : 10_000;
            conn.setConnectTimeout(timeout);
            conn.setReadTimeout(timeout);
            String m = (method != null && !method.isEmpty()) ? method.toUpperCase(Locale.ROOT) : "GET";
            conn.setRequestMethod(m);

            boolean hasUserAgent = false;
            boolean hasAcceptEncoding = false;
            if (headerNames != null && headerValues != null) {
                int count = Math.min(headerNames.length, headerValues.length);
                for (int i = 0; i < count; i++) {
                    String name = headerNames[i];
                    String value = headerValues[i];
                    if (name == null || name.isEmpty() || value == null) continue;
                    String lower = name.toLowerCase(Locale.ROOT);
                    if ("user-agent".equals(lower)) hasUserAgent = true;
                    if ("accept-encoding".equals(lower)) hasAcceptEncoding = true;
                    conn.addRequestProperty(name, value);
                }
            }
            if (!hasUserAgent) conn.setRequestProperty("User-Agent", "MTAMobile/1.0");
            if (!hasAcceptEncoding) conn.setRequestProperty("Accept-Encoding", "identity");

            boolean hasBody = body != null && body.length > 0;
            boolean wantsLength = "POST".equals(m) || "PUT".equals(m) || "PATCH".equals(m);
            if ((hasBody && !"GET".equals(m) && !"HEAD".equals(m)) || wantsLength) {
                conn.setDoOutput(true);
                conn.setFixedLengthStreamingMode(hasBody ? body.length : 0);
                try (OutputStream out = conn.getOutputStream()) {
                    if (hasBody) out.write(body);
                }
            }

            int status = conn.getResponseCode();
            String location = conn.getHeaderField("Location");
            if (location == null) location = "";

            StringBuilder headersBlock = new StringBuilder();
            Map<String, List<String>> headerFields = conn.getHeaderFields();
            if (headerFields != null) {
                for (Map.Entry<String, List<String>> entry : headerFields.entrySet()) {
                    String key = entry.getKey();
                    if (key == null) continue;
                    List<String> values = entry.getValue();
                    if (values == null) continue;
                    for (String val : values) {
                        headersBlock.append(key).append(": ").append(val == null ? "" : val).append('\n');
                    }
                }
            }

            ByteArrayOutputStream respBuf = new ByteArrayOutputStream();
            if (!"HEAD".equals(m) && status != 204 && status != 304) {
                InputStream stream = status >= 400 ? conn.getErrorStream() : conn.getInputStream();
                if (stream != null) {
                    try (InputStream in = stream) {
                        byte[] chunk = new byte[CHUNK_BYTES];
                        int n;
                        while ((n = in.read(chunk)) != -1) {
                            if (n == 0) continue;
                            if (respBuf.size() + n > MAX_FETCH_BODY_BYTES) {
                                return new Object[] {ERR_WRITE_ERROR, status, location, headersBlock.toString(), new byte[0]};
                            }
                            respBuf.write(chunk, 0, n);
                        }
                    }
                }
            }
            return new Object[] {0, status, location, headersBlock.toString(), respBuf.toByteArray()};
        } catch (SocketTimeoutException e) {
            return new Object[] {ERR_TIMEOUT, 0, "", "", new byte[0]};
        } catch (UnknownHostException e) {
            return new Object[] {ERR_COULDNT_RESOLVE_HOST, 0, "", "", new byte[0]};
        } catch (IOException e) {
            int code = conn != null ? ERR_RECV_ERROR : ERR_COULDNT_CONNECT;
            String msg = e.getMessage();
            if (msg != null && msg.toLowerCase(Locale.ROOT).contains("connect")) code = ERR_COULDNT_CONNECT;
            return new Object[] {code, 0, "", "", new byte[0]};
        } catch (IllegalArgumentException e) {
            return new Object[] {ERR_URL_MALFORMAT, 0, "", "", new byte[0]};
        } finally {
            if (conn != null) conn.disconnect();
        }
    }
}
