package org.godotengine.godot.mcp;

import android.util.Log;

import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.SocketTimeoutException;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

final class McpTunnel {
	private static final String TAG = "GodotMCPTunnel";
	private static final int RELAY_REREGISTER_MS = 30 * 60 * 1000;
	private static final int RELAY_TIMEOUT_MS = 10000;
	private static final int TUNNEL_TIMEOUT_MS = 12000;

	private static volatile boolean running = false;
	private static volatile long generation = 0;
	private static volatile boolean relayRegistered = false;
	private static volatile String publicMcpUrl = null;
	private static volatile String permanentUrl = null;
	private static volatile String relayError = null;
	private static volatile String relayUrl = "";
	private static volatile String connectCode = "";
	private static volatile String token = "";
	private static volatile int localPort = 8766;
	private static volatile Runnable onStateChanged = null;

	private static Thread tunnelThread = null;
	private static final List<Socket> sockets = Collections.synchronizedList(new ArrayList<Socket>());

	private McpTunnel() {
	}

	static synchronized void start(int port, String pRelayUrl, String pConnectCode, String pToken, Runnable pOnStateChanged) {
		String oldRelay = relayUrl;
		String oldCode = connectCode;
		boolean oldRegistered = relayRegistered;
		stopInternal(false);

		localPort = port;
		relayUrl = normalizeRelay(pRelayUrl);
		connectCode = pConnectCode == null ? "" : pConnectCode.trim();
		token = pToken == null ? "" : pToken;
		onStateChanged = pOnStateChanged;
		running = true;
		relayRegistered = false;
		publicMcpUrl = null;
		relayError = null;
		permanentUrl = relayUrl.isEmpty() || connectCode.isEmpty() ? null : relayUrl + "/api/mcp";

		if (oldRegistered && !oldCode.isEmpty() && (!oldCode.equals(connectCode) || !oldRelay.equals(relayUrl))) {
			spawnUnregister(oldRelay, oldCode);
		}

		long myGeneration = ++generation;
		Thread t = new Thread(() -> runTunnel(myGeneration), "mcp-public-tunnel");
		tunnelThread = t;
		t.start();
		notifyState();
	}

	static synchronized void stop() {
		stopInternal(true);
		notifyState();
	}

	static String getDisplayUrl() {
		String perm = permanentUrl;
		if (perm != null && !perm.isEmpty()) {
			return perm;
		}
		String pub = publicMcpUrl;
		if (pub != null && !pub.isEmpty()) {
			return pub;
		}
		return null;
	}

	private static synchronized void stopInternal(boolean unregister) {
		running = false;
		generation++;
		String oldRelay = relayUrl;
		String oldCode = connectCode;
		String oldPublicUrl = publicMcpUrl;
		boolean oldRegistered = relayRegistered;
		relayRegistered = false;
		publicMcpUrl = null;
		permanentUrl = null;
		relayError = null;

		Thread t = tunnelThread;
		tunnelThread = null;
		if (t != null) {
			t.interrupt();
		}

		List<Socket> copy;
		synchronized (sockets) {
			copy = new ArrayList<>(sockets);
			sockets.clear();
		}
		for (Socket s : copy) {
			closeQuietly(s);
		}

		if (unregister && oldRegistered && !oldCode.isEmpty()) {
			spawnOffline(oldRelay, oldCode, oldPublicUrl, token);
		}
	}

	private static void runTunnel(long myGeneration) {
		while (running && myGeneration == generation) {
			TunnelRegistration reg;
			try {
				reg = registerTunnel();
			} catch (Exception e) {
				relayError = e.getMessage();
				Log.w(TAG, "tunnel registration failed: " + e.getMessage());
				notifyState();
				sleep(5000);
				continue;
			}
			if (!running || myGeneration != generation || reg == null) {
				return;
			}

			String base = reg.url.endsWith("/") ? reg.url.substring(0, reg.url.length() - 1) : reg.url;
			publicMcpUrl = base + "/mcp";
			if (!relayUrl.isEmpty() && !connectCode.isEmpty()) {
				permanentUrl = relayUrl + "/api/mcp";
			}
			Log.i(TAG, "tunnel online: " + publicMcpUrl);
			notifyState();

			int poolSize = Math.max(1, Math.min(6, reg.maxConn));
			for (int i = 0; i < poolSize; i++) {
				Thread worker = new Thread(() -> workerLoop(myGeneration, reg), "mcp-tunnel-worker-" + i);
				worker.start();
			}

			Thread relayThread = new Thread(() -> relayKeeper(myGeneration), "mcp-relay-keeper");
			relayThread.start();
			return;
		}
	}

	private static void relayKeeper(long myGeneration) {
		long next = 0;
		while (running && myGeneration == generation) {
			long now = System.currentTimeMillis();
			if (now >= next) {
				boolean ok = registerRelay(myGeneration);
				next = System.currentTimeMillis() + (ok ? RELAY_REREGISTER_MS : 30000);
				if (!ok) {
					Log.w(TAG, "relay registration failed: " + relayError);
				}
				notifyState();
			}
			sleep(1000);
		}
	}

	private static boolean registerRelay(long myGeneration) {
		if (myGeneration != generation) {
			return false;
		}
		String base = relayUrl;
		String code = connectCode;
		String mcpUrl = publicMcpUrl;
		if (base.isEmpty() || code.isEmpty() || mcpUrl == null || mcpUrl.isEmpty()) {
			relayError = "Relay URL atau connect code kosong";
			relayRegistered = false;
			return false;
		}
		HttpURLConnection conn = null;
		try {
			conn = openJson(base + "/api/register", "POST", RELAY_TIMEOUT_MS);
			JSONObject body = new JSONObject();
			body.put("key", code);
			body.put("tunnelUrl", mcpUrl);
			body.put("token", token);
			byte[] payload = body.toString().getBytes(StandardCharsets.UTF_8);
			conn.setFixedLengthStreamingMode(payload.length);
			try (OutputStream out = conn.getOutputStream()) {
				out.write(payload);
			}
			int status = conn.getResponseCode();
			if (myGeneration != generation) {
				return false;
			}
			if (status >= 200 && status < 300) {
				relayRegistered = true;
				relayError = null;
				return true;
			}
			relayRegistered = false;
			relayError = "Relay HTTP " + status;
			return false;
		} catch (Exception e) {
			if (myGeneration == generation) {
				relayRegistered = false;
				relayError = e.getMessage();
			}
			return false;
		} finally {
			if (conn != null) {
				conn.disconnect();
			}
		}
	}

	private static void spawnOffline(String base, String code, String tunnelUrl, String pToken) {
		new Thread(() -> markOffline(base, code, tunnelUrl, pToken), "mcp-relay-offline").start();
	}

	private static void markOffline(String base, String code, String tunnelUrl, String pToken) {
		if (base == null || base.isEmpty() || code == null || code.isEmpty()) {
			return;
		}
		HttpURLConnection conn = null;
		try {
			conn = openJson(base + "/api/register", "POST", 5000);
			JSONObject body = new JSONObject();
			body.put("key", code);
			body.put("tunnelUrl", tunnelUrl == null || tunnelUrl.isEmpty() ? "https://offline.invalid/mcp" : tunnelUrl);
			body.put("token", pToken == null ? "" : pToken);
			body.put("online", false);
			byte[] payload = body.toString().getBytes(StandardCharsets.UTF_8);
			conn.setFixedLengthStreamingMode(payload.length);
			try (OutputStream out = conn.getOutputStream()) {
				out.write(payload);
			}
			conn.getResponseCode();
		} catch (Exception ignored) {
		} finally {
			if (conn != null) {
				conn.disconnect();
			}
		}
	}

	private static void spawnUnregister(String base, String code) {
		new Thread(() -> unregisterRelay(base, code), "mcp-relay-unregister").start();
	}

	private static void unregisterRelay(String base, String code) {
		if (base == null || base.isEmpty() || code == null || code.isEmpty()) {
			return;
		}
		HttpURLConnection conn = null;
		try {
			conn = openJson(base + "/api/register?key=" + code, "DELETE", 5000);
			byte[] payload = ("{\"key\":\"" + code + "\"}").getBytes(StandardCharsets.UTF_8);
			conn.setFixedLengthStreamingMode(payload.length);
			try (OutputStream out = conn.getOutputStream()) {
				out.write(payload);
			}
			conn.getResponseCode();
		} catch (Exception ignored) {
		} finally {
			if (conn != null) {
				conn.disconnect();
			}
		}
	}

	private static TunnelRegistration registerTunnel() throws Exception {
		String lastError = "";
		String[][] endpoints = {
				{ "localtunnel.me", "https://localtunnel.me/?new" },
				{ "loca.lt", "https://loca.lt/?new" }
		};
		for (String[] endpoint : endpoints) {
			HttpURLConnection conn = null;
			try {
				conn = openJson(endpoint[1], "GET", TUNNEL_TIMEOUT_MS);
				int status = conn.getResponseCode();
				if (status < 200 || status >= 300) {
					lastError = endpoint[1] + ": HTTP " + status;
					continue;
				}
				String text = readAll(conn.getInputStream());
				JSONObject json = new JSONObject(text);
				String url = json.getString("url");
				int port = json.getInt("port");
				int maxConn = json.optInt("max_conn_count", 4);
				return new TunnelRegistration(endpoint[0], port, url, maxConn);
			} catch (Exception e) {
				lastError = endpoint[1] + ": " + e.getMessage();
			} finally {
				if (conn != null) {
					conn.disconnect();
				}
			}
		}
		throw new IOException("Gagal membuka tunnel (" + lastError + ")");
	}

	private static void workerLoop(long myGeneration, TunnelRegistration reg) {
		while (running && myGeneration == generation) {
			Socket remote = null;
			Socket local = null;
			try {
				remote = new Socket();
				remote.connect(new InetSocketAddress(reg.host, reg.port), TUNNEL_TIMEOUT_MS);
				remote.setTcpNoDelay(true);
				remote.setSoTimeout(500);
				addSocket(remote);

				InputStream remoteIn = remote.getInputStream();
				byte[] first = new byte[8192];
				int firstLen = -1;
				while (running && myGeneration == generation) {
					try {
						firstLen = remoteIn.read(first);
						break;
					} catch (SocketTimeoutException ignored) {
					}
				}
				if (!running || myGeneration != generation || firstLen <= 0) {
					continue;
				}
				remote.setSoTimeout(0);

				local = new Socket("127.0.0.1", localPort);
				local.setTcpNoDelay(true);
				addSocket(local);

				OutputStream localOut = local.getOutputStream();
				localOut.write(first, 0, firstLen);
				localOut.flush();

				InputStream localIn = local.getInputStream();
				OutputStream remoteOut = remote.getOutputStream();
				final Socket remoteConn = remote;
				final Socket localConn = local;

				Thread up = new Thread(() -> pipe(remoteIn, localOut, localConn, myGeneration), "mcp-tunnel-up");
				Thread down = new Thread(() -> pipe(localIn, remoteOut, remoteConn, myGeneration), "mcp-tunnel-down");
				up.start();
				down.start();
				up.join();
				down.join();
			} catch (Exception e) {
				if (running) {
					Log.d(TAG, "tunnel connection closed: " + e.getMessage());
				}
			} finally {
				removeSocket(remote);
				removeSocket(local);
				closeQuietly(local);
				closeQuietly(remote);
				if (running) {
					sleep(250);
				}
			}
		}
	}

	private static void pipe(InputStream in, OutputStream out, Socket target, long myGeneration) {
		byte[] buf = new byte[16384];
		try {
			int n;
			while (running && myGeneration == generation && (n = in.read(buf)) != -1) {
				out.write(buf, 0, n);
				out.flush();
			}
		} catch (IOException ignored) {
		} finally {
			try {
				target.shutdownOutput();
			} catch (IOException ignored) {
			}
		}
	}

	private static HttpURLConnection openJson(String url, String method, int timeoutMs) throws IOException {
		HttpURLConnection conn = (HttpURLConnection) new URL(url).openConnection();
		conn.setRequestMethod(method);
		conn.setConnectTimeout(timeoutMs);
		conn.setReadTimeout(timeoutMs);
		conn.setRequestProperty("Accept", "application/json");
		conn.setRequestProperty("Content-Type", "application/json; charset=utf-8");
		conn.setRequestProperty("User-Agent", "godot-mcp/4.8");
		conn.setUseCaches(false);
		if ("POST".equals(method) || "DELETE".equals(method)) {
			conn.setDoOutput(true);
		}
		return conn;
	}

	private static String readAll(InputStream in) throws IOException {
		try (InputStream stream = in; ByteArrayOutputStream out = new ByteArrayOutputStream()) {
			byte[] buf = new byte[8192];
			int n;
			while ((n = stream.read(buf)) != -1) {
				out.write(buf, 0, n);
			}
			return out.toString(StandardCharsets.UTF_8.name());
		}
	}

	private static String normalizeRelay(String value) {
		String relay = value == null ? "" : value.trim();
		while (relay.endsWith("/")) {
			relay = relay.substring(0, relay.length() - 1);
		}
		if (relay.isEmpty()) {
			return "";
		}
		if (!relay.startsWith("http://") && !relay.startsWith("https://")) {
			relay = "https://" + relay;
		}
		return relay;
	}

	private static void addSocket(Socket socket) {
		if (socket != null) {
			sockets.add(socket);
		}
	}

	private static void removeSocket(Socket socket) {
		if (socket != null) {
			sockets.remove(socket);
		}
	}

	private static void closeQuietly(Socket socket) {
		if (socket != null) {
			try {
				socket.close();
			} catch (IOException ignored) {
			}
		}
	}

	private static void sleep(long ms) {
		try {
			Thread.sleep(ms);
		} catch (InterruptedException e) {
			Thread.currentThread().interrupt();
		}
	}

	private static void notifyState() {
		Runnable cb = onStateChanged;
		if (cb != null) {
			cb.run();
		}
	}

	private static final class TunnelRegistration {
		final String host;
		final int port;
		final String url;
		final int maxConn;

		TunnelRegistration(String host, int port, String url, int maxConn) {
			this.host = host;
			this.port = port;
			this.url = url;
			this.maxConn = maxConn;
		}
	}
}
