# Godot MCP Server (module: godot_mcp)

MCP (Model Context Protocol) server bawaan editor Godot 4.8-dev (build fork arm64).
AI agent bisa mengontrol editor dan membuat game: scene, node, script, run game, screenshot, dan lain-lain.

## Fitur

- **Transport**: Streamable HTTP (`POST /mcp`) dan SSE (`GET /sse` + `POST /messages`) — bisa dipilih lewat setting `network/mcp/transport`
- **Jaringan**: pilihan `network/mcp/bind_mode` = LAN (`0.0.0.0`, IP di-generate otomatis) atau Localhost saja — URL siap pakai tampil di notifikasi & bisa disalin
- **Tunnel publik native**: `network/mcp/public_tunnel` membuka localtunnel dari dalam aplikasi, lalu mendaftarkan URL ke relay permanen. Tidak butuh Termux atau binary eksternal.
- **Aktivasi cepat**: tombol **MCP** dengan indikator merah/hijau di toolbar utama, tepat setelah Main Menu. Klik untuk membuka panel MCP, lalu nyalakan/matikan server dari sana. Setting `network/mcp/enabled` tetap tersedia di Editor > Editor Settings.
- **Notifikasi Android**: "Server MCP hidup" + tombol **"Salin URL MCP"** dan **"Matikan server"**. URL yang disalin adalah URL relay permanen jika tunnel aktif.
- **Token auth**: `network/mcp/token`; jika diisi, semua request wajib `Authorization: Bearer <token>`. Token dibuat otomatis saat tunnel publik pertama kali diaktifkan.
- **Kosongkan token**: token otomatis dikosongkan saat tunnel publik dimatikan, tanpa konfirmasi. MCP lokal/LAN lalu bisa diakses tanpa header `Authorization`. Tombol **Kosongkan** di tab **Konfigurasi** juga menghapus token kapan saja.
- **MCP developer tools**: project info, filesystem access **tanpa batas project** (path absolut selama diizinkan Android), modeling, material/lighting, camera, UI, scene hierarchy/editing, node property inspection, script creation/checking, resource validation, error/log diagnostics, run/stop game, screenshots, batch execution, dan `editor_mobile_info`. Tidak ada pembatasan grup tool; akses dikendalikan oleh token/URL.
- **Notifikasi MCP ke client**: `notifications/scene_changed`, `notifications/game_started`, `notifications/game_stopped`

## Konfigurasi (Editor > Editor Settings, cari "mcp")

| Setting | Default | Keterangan |
|---|---|---|
| `network/mcp/enabled` | `false` | aktif/tidak; juga bisa lewat tombol MCP di top bar |
| `network/mcp/transport` | `0` (Both) | Both (Streamable HTTP + SSE), Streamable HTTP only, SSE only |
| `network/mcp/bind_mode` | `0` (LAN) | LAN = akses dari perangkat lain; Localhost = `127.0.0.1` saja |
| `network/mcp/port` | `8766` | port HTTP |
| `network/mcp/token` | (kosong) | jika diisi, client wajib kirim `Authorization: Bearer <token>` |
| `network/mcp/public_tunnel` | `false` | buka tunnel publik localtunnel + daftar ke relay |
| `network/mcp/relay_url` | `https://godot-mcp-relay.vercel.app` | base URL relay permanen |
| `network/mcp/connect_code` | (kosong) | kode URL permanen; dibuat otomatis (99 karakter) |

Perubahan setting diterapkan otomatis (server restart sendiri setelah project terbuka).

## Endpoint

```
POST /mcp        Streamable HTTP (json-rpc; Accept: text/event-stream juga didukung)
GET  /sse        SSE stream  (session id via header Mcp-Session-Id atau query ?sessionId=)
POST /messages   SSE transport (kiim request client → server)
GET  /           info server
```

## Cara pakai dari client

Semua client MCP standar bisa pakai. Contoh:

**RikkaHub (di tablet, localhost):**
```json
{
  "mcpServers": {
    "godot": {
      "type": "streamable_http",
      "url": "http://127.0.0.1:8766/mcp"
    }
  }
}
```

**RikkaHub / perangkat lain (LAN):** ganti `127.0.0.1` dengan IP tablet.

**OpenCode CLI** (`opencode.json`):
```json
{
  "mcp": {
    "godot": {
      "type": "remote",
      "url": "http://<ip-tablet>:8766/mcp",
      "enabled": true
    }
  }
}
```

**Codex CLI:**
```
codex mcp add godot --transport http --url http://<ip-tablet>:8766/mcp
```

**Claude CLI:**
```
claude mcp add --transport http godot http://<ip-tablet>:8766/mcp
# atau transport SSE:
claude mcp add --transport sse godot http://<ip-tablet>:8766/sse
```

Dengan token:
```
claude mcp add --transport http godot http://<ip-tablet>:8766/mcp --header "Authorization: Bearer <token>"
```

## Tunnel publik + relay permanen

Aktifkan `network/mcp/public_tunnel` di Editor Settings. Alur:

1. Server MCP lokal tetap berjalan di `127.0.0.1:8766` (atau bind yang dipilih).
2. Android service membuka localtunnel (`https://localtunnel.me/?new`, fallback `https://loca.lt/?new`).
3. Service mendaftarkan URL tunnel ke relay: `POST <relay_url>/api/register` dengan `key`, `tunnelUrl`, dan `token`.
4. Relay memberi URL permanen: `<relay_url>/api/mcp/<connect_code>`.
5. Notifikasi Android menampilkan URL permanen; tombol **Salin URL MCP** menyalin URL tersebut.
6. Heartbeat relay setiap 30 menit; registrasi dihapus saat server dimatikan.

Relay yang dipakai default adalah relay Rustudio. Bisa diganti ke relay sendiri selama API-nya sama. Token dan connect code dibuat otomatis jika kosong; keduanya disimpan di Editor Settings.

## Contoh dialog AI

> "Buat scene gameplay.tscn dengan root Node2D bernama Game, tambahkan Sprite2D dan child script player.gd" → AI memanggil `create_scene`, `add_node`, `write_script`, `attach_script`
> "Jalankan main scene" → `run_main_scene`; "tangkapan layar" → `screenshot`

## Catatan

- Screenshot game berjalan: pada editor Android, game berjalan di proses terpisah → screenshot diambil dari viewport editor/simulasi, bukan proses game.
- `send_input` kontrol berjalan untuk game yang dijalankan dalam proses yang sama (desktop). Di Android gunakan `action`-based input.
- Saat MCP dimatikan lewat notifikasi, server berhenti sampai dinyalakan lagi (dari Editor Settings `network/mcp/enabled` atau aplikasi di-restart).
- Tunnel publik membuka semua tool MCP. Lindungi dengan token dan jangan bagikan URL permanen. URL permanen berfungsi sebagai kredensial.

## Download APK (build GitHub Actions)

Tiap build sukses membuat **GitHub Release per-build** berisi APK editor arm64 — klik link di halaman release = download APK langsung (bukan zip artifact):

```
https://github.com/hazn75206-sketch/godot-4.8/releases
```