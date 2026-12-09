import asyncio
import base64
import hashlib
import hmac
import json
import logging
import os
import secrets
import socket
import time
from contextlib import asynccontextmanager
from pathlib import Path
from typing import List, Optional

from fastapi import (
    FastAPI, WebSocket, WebSocketDisconnect, HTTPException,
    status, Depends, UploadFile, File, Form, Query, Header
)
from fastapi.middleware.cors import CORSMiddleware
from fastapi.staticfiles import StaticFiles
from pydantic import BaseModel, Field
import paho.mqtt.client as mqtt
from sqlalchemy.orm import Session

from database import (
    init_db, get_db, SessionLocal,
    DeviceModel, TelemetryLogModel, FeedLogModel, ScheduleModel, ThresholdModel,
    AlertModel, CameraSnapshotModel, UserModel
)

# Setup direktori penyimpanan foto ESP32-CAM
BASE_DIR = Path(__file__).resolve().parent
FRONTEND_CAMERA_DIR = BASE_DIR.parent / "frontend" / "public" / "camera"
BACKEND_STATIC_CAMERA_DIR = BASE_DIR / "static" / "camera"

FRONTEND_CAMERA_DIR.mkdir(parents=True, exist_ok=True)
BACKEND_STATIC_CAMERA_DIR.mkdir(parents=True, exist_ok=True)

# Configure logging
logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(name)s: %(message)s"
)
logger = logging.getLogger("sipio-fastapi")

# MQTT Configuration (PRD Section 11 & 12)
MQTT_BROKER_HOST = os.getenv("MQTT_BROKER_HOST", "localhost")
MQTT_BROKER_PORT = int(os.getenv("MQTT_BROKER_PORT", 1883))
MQTT_USERNAME = os.getenv("MQTT_USERNAME", "")
MQTT_PASSWORD = os.getenv("MQTT_PASSWORD", "")

# MQTT Topics (PRD Section 11 & Backward-Compatible Aliases)
TOPIC_TELEMETRY = "fish/feeder01/telemetry"
TOPIC_FEEDER_STATUS = "fish/feeder01/status"
TOPIC_CAM_STATUS = "fish/feeder01/cam/status"
TOPIC_FEED_CMD = "fish/feeder01/cmd/feed"
TOPIC_EVENT_FEED = "fish/feeder01/event/feed"
TOPIC_EVENT_SKIP = "fish/feeder01/event/skip"
TOPIC_SCHEDULES = "fish/feeder01/cfg/schedule"
TOPIC_THRESHOLDS = "fish/feeder01/cfg/thresholds"

# Legacy aliases
LEGACY_TOPIC_TELEMETRY = "sipio/feeder/telemetry"
LEGACY_TOPIC_FEEDER_STATUS = "sipio/feeder/status"
LEGACY_TOPIC_CAM_STATUS = "sipio/camera/status"
LEGACY_TOPIC_FEED_CMD = "sipio/feeder/command"
LEGACY_TOPIC_SCHEDULES = "sipio/feeder/schedules"

# -------------------------------------------------------------
# Data Models (Pydantic v2)
# -------------------------------------------------------------
class TelemetryData(BaseModel):
    temp: float = Field(0.0, description="Suhu air kolam dari sensor DS18B20 (°C)")
    level_ok: bool = Field(True, description="Level air kolam aman (Float Switch GPIO14)")
    feed_ok: Optional[bool] = Field(None, description="Ketersediaan pakan dari sensor IR FC-51 GPIO12 (True = ada <=65mm, False = habis)")
    rssi: int = Field(0, description="Kekuatan sinyal WiFi ESP8266 (dBm)")
    esp_online: bool = Field(False, description="Status online modul feeder ESP8266")
    cam_online: bool = Field(False, description="Status online modul kamera ESP32-CAM")
    timestamp: int = Field(default_factory=lambda: int(time.time() * 1000))

class FeedRequest(BaseModel):
    duration_ms: int = Field(750, ge=200, le=5000, description="Durasi putaran motor servo pelet (ms)")
    source: str = Field("Manual (Dashboard)", description="Sumber pemicu aksi pakan")
    bypass_cooldown: bool = Field(False, description="Lewati jeda waktu 30 menit (hanya untuk pengujian simulasi)")

class ScheduleItem(BaseModel):
    id: int
    time: str = Field(..., pattern=r"^\d{2}:\d{2}$", description="Jam pemberian pakan (HH:MM)")
    duration_ms: int = Field(750, ge=200, le=5000)
    days: str = Field("Setiap Hari")
    enabled: bool = Field(True)
    synced: bool = Field(True)

class ScheduleCreate(BaseModel):
    time: str = Field(..., pattern=r"^\d{2}:\d{2}$")
    duration_ms: int = Field(750, ge=200, le=5000)
    days: str = Field("Setiap Hari")

class ThresholdsConfig(BaseModel):
    temp_min: float = 24.0
    temp_max: float = 32.0
    min_gap_min: int = 30
    default_duration_ms: int = 750
    offline_after_s: int = 60
    camera_interval_s: int = 300

# -------------------------------------------------------------
# In-Memory State
# -------------------------------------------------------------
current_telemetry = TelemetryData()
current_thresholds = ThresholdsConfig()
start_time = time.time()
mqtt_connected = False
has_real_telemetry = False
esp_last_seen_ms: int = 0
cam_last_seen_ms: int = 0
pending_camera_capture: Optional[dict] = None
pending_camera_move: Optional[dict] = None
camera_servo_busy: bool = False
camera_servo_target: str = "kolam"
camera_servo_busy_until_ms: int = 0
last_feed_epoch_s: float = 0.0  # Merekam epoch pemberian pakan terakhir untuk validasi jeda 30 menit
last_remote_feed_epoch_s: float = 0.0  # Merekam epoch perintah feed terakhir dari Web/API untuk dedup MQTT
main_event_loop: Optional[asyncio.AbstractEventLoop] = None

# -------------------------------------------------------------
# WebSocket Connection Manager
# -------------------------------------------------------------
class ConnectionManager:
    def __init__(self):
        self.active_connections: List[WebSocket] = []

    async def connect(self, websocket: WebSocket):
        await websocket.accept()
        self.active_connections.append(websocket)
        logger.info(f"WebSocket client terhubung. Total klien: {len(self.active_connections)}")
        # Kirim telemetri awal segera setelah koneksi terbuka
        await websocket.send_json({
            "type": "telemetry",
            "data": current_telemetry.model_dump(),
            "mqtt_connected": mqtt_connected,
            "has_real_telemetry": has_real_telemetry
        })

    def disconnect(self, websocket: WebSocket):
        if websocket in self.active_connections:
            self.active_connections.remove(websocket)
            logger.info(f"WebSocket client terputus. Total klien: {len(self.active_connections)}")

    async def broadcast(self, message: dict):
        for connection in list(self.active_connections):
            try:
                await connection.send_json(message)
            except Exception as e:
                logger.warning(f"Gagal mengirim ke WS client: {e}")
                self.disconnect(connection)

ws_manager = ConnectionManager()

def schedule_ws_broadcast(message: dict):
    """Menjadwalkan broadcast WebSocket secara thread-safe dari thread callback MQTT"""
    if main_event_loop and not main_event_loop.is_closed():
        asyncio.run_coroutine_threadsafe(ws_manager.broadcast(message), main_event_loop)

# -------------------------------------------------------------
# MQTT Client Handler
# -------------------------------------------------------------
def on_mqtt_connect(client, userdata, flags, reason_code, properties=None):
    global mqtt_connected
    is_ok = (reason_code == 0) if isinstance(reason_code, int) else (not getattr(reason_code, "is_failure", False))
    if is_ok:
        mqtt_connected = True
        logger.info(f"Terhubung ke broker MQTT ({MQTT_BROKER_HOST}:{MQTT_BROKER_PORT})")
        client.subscribe([
            (TOPIC_TELEMETRY, 0),
            (TOPIC_FEEDER_STATUS, 0),
            (TOPIC_CAM_STATUS, 0),
            (TOPIC_EVENT_FEED, 0),
            (TOPIC_EVENT_SKIP, 0),
            (LEGACY_TOPIC_TELEMETRY, 0),
            (LEGACY_TOPIC_FEEDER_STATUS, 0),
            (LEGACY_TOPIC_CAM_STATUS, 0)
        ])
    else:
        mqtt_connected = False
        logger.warning(f"Koneksi broker MQTT gagal dengan kode respon: {reason_code}")

def on_mqtt_disconnect(client, userdata, disconnect_flags, reason_code=None, properties=None):
    global mqtt_connected
    mqtt_connected = False
    logger.warning(f"Terputus dari broker MQTT (kode: {reason_code}).")

def on_mqtt_message(client, userdata, msg):
    global has_real_telemetry, esp_last_seen_ms, last_feed_epoch_s
    try:
        topic = msg.topic
        payload_str = msg.payload.decode('utf-8')
        now_ms = int(time.time() * 1000)

        if topic in [TOPIC_TELEMETRY, LEGACY_TOPIC_TELEMETRY]:
            payload = json.loads(payload_str)
            # Abaikan payload event feed/skip yang ikut ter-publish ke TOPIC_TELEMETRY oleh firmware
            if "temp" not in payload and "rssi" not in payload:
                current_telemetry.esp_online = True
                esp_last_seen_ms = now_ms
                return

            raw_temp = payload.get("temp")
            temp_valid = bool(payload.get("temp_valid", True))
            if raw_temp is not None:
                parsed_temp = float(raw_temp)
                if not temp_valid or parsed_temp <= -50.0 or parsed_temp >= 85.0 or parsed_temp <= 0.0:
                    temp_valid = False
                    current_telemetry.temp = 0.0
                else:
                    current_telemetry.temp = parsed_temp
            else:
                temp_valid = False

            current_telemetry.level_ok = bool(payload.get("level_ok", current_telemetry.level_ok))
            if "feed_ok" in payload:
                current_telemetry.feed_ok = bool(payload.get("feed_ok"))
            elif "feed_empty" in payload:
                current_telemetry.feed_ok = not bool(payload.get("feed_empty"))
            current_telemetry.rssi = int(payload.get("rssi", current_telemetry.rssi))
            current_telemetry.esp_online = True
            current_telemetry.timestamp = now_ms
            esp_last_seen_ms = now_ms
            has_real_telemetry = True

            # Rekam pembacaan sensor nyata ke database (jangan catat jika sensor suhu terputus)
            try:
                with SessionLocal() as db_session:
                    if temp_valid:
                        db_session.add(TelemetryLogModel(
                            device_id="feeder01",
                            temp=current_telemetry.temp,
                            level_ok=current_telemetry.level_ok,
                            rssi=current_telemetry.rssi,
                            timestamp=current_telemetry.timestamp
                        ))
                    dev = db_session.query(DeviceModel).filter_by(id="feeder01").first()
                    if dev:
                        dev.is_online = True
                        dev.last_seen = now_ms
                    db_session.commit()
            except Exception as db_err:
                logger.warning(f"Gagal mencatat telemetri MQTT ke database: {db_err}")

            # Siarkan secara real-time ke semua dashboard WebSocket
            schedule_ws_broadcast({
                "type": "telemetry",
                "data": current_telemetry.model_dump(),
                "mqtt_connected": mqtt_connected,
                "has_real_telemetry": True
            })

        elif topic in [TOPIC_FEEDER_STATUS, LEGACY_TOPIC_FEEDER_STATUS]:
            is_online = (payload_str.strip().lower() == "online")
            current_telemetry.esp_online = is_online
            if is_online:
                esp_last_seen_ms = now_ms
            try:
                with SessionLocal() as db_session:
                    dev = db_session.query(DeviceModel).filter_by(id="feeder01").first()
                    if dev:
                        dev.is_online = is_online
                        dev.last_seen = now_ms
                        db_session.commit()
            except Exception:
                pass
            schedule_ws_broadcast({
                "type": "telemetry",
                "data": current_telemetry.model_dump(),
                "mqtt_connected": mqtt_connected,
                "has_real_telemetry": has_real_telemetry
            })

        elif topic in [TOPIC_CAM_STATUS, LEGACY_TOPIC_CAM_STATUS]:
            current_telemetry.cam_online = (payload_str.strip().lower() == "online")
            schedule_ws_broadcast({
                "type": "telemetry",
                "data": current_telemetry.model_dump(),
                "mqtt_connected": mqtt_connected,
                "has_real_telemetry": has_real_telemetry
            })

        elif topic == TOPIC_EVENT_FEED:
            try:
                payload = json.loads(payload_str)
                src = payload.get("source", "Jadwal Otomatis (ESP)")
                dur = int(payload.get("duration_ms", 2000))
                reason = payload.get("reason", "Selesai tepat waktu")
                now_sec = time.time()
                last_feed_epoch_s = now_sec

                with SessionLocal() as db_session:
                    # Deduplikasi hanya jika event berasal dari konfirmasi MQTT perintah web baru-baru ini (<15 dtk)
                    recent_manual = None
                    is_remote_confirm = (src == "Manual (MQTT Remote)") and (now_sec - last_remote_feed_epoch_s < 15.0)
                    if is_remote_confirm:
                        recent_manual = (
                            db_session.query(FeedLogModel)
                            .filter(FeedLogModel.result == "done")
                            .order_by(FeedLogModel.id.desc())
                            .first()
                        )
                    if (
                        recent_manual
                        and "Manual" in recent_manual.source
                        and "Tombol" not in recent_manual.source
                        and recent_manual.duration_ms == dur
                        and "Dikonfirmasi" not in recent_manual.reason
                    ):
                        recent_manual.reason = f"Dikonfirmasi perangkat: {reason} ({dur}ms)"
                        db_session.commit()
                        db_session.refresh(recent_manual)
                        target_log = recent_manual
                    else:
                        target_log = FeedLogModel(
                            device_id="feeder01",
                            timestamp_str=time.strftime("%d %b %Y %H:%M:%S"),
                            source=src,
                            duration_ms=dur,
                            result="done",
                            reason=reason
                        )
                        db_session.add(target_log)
                        db_session.commit()
                        db_session.refresh(target_log)

                    log_entry = {
                        "id": target_log.id,
                        "timestamp": target_log.timestamp_str,
                        "source": target_log.source,
                        "duration_ms": target_log.duration_ms,
                        "result": target_log.result,
                        "reason": target_log.reason
                    }
                    schedule_ws_broadcast({
                        "type": "feed_event",
                        "data": log_entry
                    })
            except Exception as err:
                logger.warning(f"Gagal mencatat event/feed: {err}")

        elif topic == TOPIC_EVENT_SKIP:
            try:
                payload = json.loads(payload_str)
                reason_code = payload.get("reason", "unknown")
                src = payload.get("source", "Jadwal Otomatis (ESP)")
                reason_map = {
                    "low_level": "Level air di bawah batas aman (Float Switch)",
                    "temperature_out_of_range": f"Suhu air kolam ({payload.get('temp', current_telemetry.temp)}°C) di luar batas aman layak makan",
                    "cooldown_active": "Jeda waktu minimal antar pakan belum terpenuhi"
                }
                reason_text = reason_map.get(reason_code, f"Pakan ditunda: {reason_code}")
                with SessionLocal() as db_session:
                    new_skip = FeedLogModel(
                        device_id="feeder01",
                        timestamp_str=time.strftime("%d %b %Y %H:%M:%S"),
                        source=src,
                        duration_ms=int(payload.get("duration_ms", 2000)),
                        result="skipped",
                        reason=reason_text
                    )
                    db_session.add(new_skip)

                    new_alert = AlertModel(
                        device_id="feeder01",
                        ts=now_ms,
                        alert_type="interlock_" + reason_code,
                        message=reason_text,
                        acknowledged=False
                    )
                    db_session.add(new_alert)
                    db_session.commit()
                    db_session.refresh(new_skip)

                    log_entry = {
                        "id": new_skip.id,
                        "timestamp": new_skip.timestamp_str,
                        "source": new_skip.source,
                        "duration_ms": new_skip.duration_ms,
                        "result": new_skip.result,
                        "reason": new_skip.reason
                    }
                    schedule_ws_broadcast({
                        "type": "feed_event",
                        "data": log_entry
                    })
            except Exception as err:
                logger.warning(f"Gagal mencatat event/skip: {err}")
    except Exception as e:
        logger.error(f"Error memproses pesan MQTT ({msg.topic}): {e}")

mqtt_client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="sipio_fastapi_backend")
mqtt_client.on_connect = on_mqtt_connect
mqtt_client.on_disconnect = on_mqtt_disconnect
mqtt_client.on_message = on_mqtt_message

if MQTT_USERNAME and MQTT_PASSWORD:
    mqtt_client.username_pw_set(MQTT_USERNAME, MQTT_PASSWORD)

# -------------------------------------------------------------
# Background Periodic Telemetry & Heartbeat Task
# -------------------------------------------------------------
async def periodic_telemetry_loop():
    """Background task yang memantau timeout perangkat & menyiarkan heartbeat WebSocket ke frontend"""
    global mqtt_connected
    while True:
        try:
            mqtt_connected = bool(mqtt_client.is_connected())
            now_ms = int(time.time() * 1000)

            # Deteksi offline otomatis jika ESP8266 atau ESP32-CAM tidak mengirim sinyal melebihi offline_after_s
            timeout_ms = max(15, current_thresholds.offline_after_s) * 1000
            if current_telemetry.esp_online and esp_last_seen_ms > 0:
                if (now_ms - esp_last_seen_ms) > timeout_ms:
                    current_telemetry.esp_online = False
                    logger.warning("ESP8266 tidak mengirim telemetri melewati batas waktu; ditandai offline.")

            if current_telemetry.cam_online and cam_last_seen_ms > 0:
                if (now_ms - cam_last_seen_ms) > timeout_ms:
                    current_telemetry.cam_online = False
                    logger.warning("ESP32-CAM tidak mengirim heartbeat melewati batas waktu; ditandai offline.")

            # Broadcast status terkini ke semua WebSocket dashboard yang aktif
            await ws_manager.broadcast({
                "type": "telemetry",
                "data": current_telemetry.model_dump(),
                "mqtt_connected": mqtt_connected,
                "has_real_telemetry": has_real_telemetry
            })
        except Exception as e:
            logger.error(f"Error pada loop telemetri: {e}")

        await asyncio.sleep(5.0)

# -------------------------------------------------------------
# LAN Auto-Discovery (UDP 8889 Beacon & UDP 8888 Responder)
# -------------------------------------------------------------
def get_active_lan_ips() -> List[str]:
    ips: List[str] = []
    try:
        probe_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            probe_sock.connect(("1.1.1.1", 80))
            primary_ip = probe_sock.getsockname()[0]
            if primary_ip and not primary_ip.startswith("127.") and primary_ip not in ips:
                ips.append(primary_ip)
        except OSError:
            pass
        finally:
            probe_sock.close()

        hostname = socket.gethostname()
        for info in socket.getaddrinfo(hostname, None, socket.AF_INET):
            ip = info[4][0]
            if not ip.startswith("127.") and ip not in ips:
                ips.append(ip)
    except Exception as e:
        logger.debug(f"Gagal membaca daftar IP LAN: {e}")
    return ips


def _pick_matching_lan_ip(peer_ip: str, lan_ips: List[str]) -> Optional[str]:
    peer_parts = peer_ip.split(".")
    if len(peer_parts) == 4:
        for ip in lan_ips:
            if ip.split(".")[:3] == peer_parts[:3]:
                return ip
        for ip in lan_ips:
            if ip.split(".")[:2] == peer_parts[:2]:
                return ip
    return lan_ips[0] if lan_ips else None


async def sipio_discovery_beacon_loop():
    """Menyiarkan identitas server SiPIO secara berkala ke UDP port 8889 di tiap NIC aktif."""
    while True:
        try:
            for ip in get_active_lan_ips():
                parts = ip.split(".")
                if len(parts) != 4:
                    continue
                payload = json.dumps({
                    "service": "sipio",
                    "ip": ip,
                    "http_port": 8000,
                    "mqtt_port": MQTT_BROKER_PORT,
                }).encode("utf-8")
                subnet_bcast = f"{parts[0]}.{parts[1]}.{parts[2]}.255"
                sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                try:
                    sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
                    sock.bind((ip, 0))
                    for target in (subnet_bcast, "255.255.255.255"):
                        try:
                            sock.sendto(payload, (target, 8889))
                        except OSError:
                            pass
                except OSError:
                    pass
                finally:
                    sock.close()
        except asyncio.CancelledError:
            raise
        except Exception as e:
            logger.debug(f"Error beacon discovery UDP: {e}")

        await asyncio.sleep(2.0)


async def sipio_discovery_responder_loop():
    """Mendengarkan probe UDP port 8888 ('SIPIO_DISCOVER') dan membalas IP server yang cocok."""
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.bind(("0.0.0.0", 8888))
        sock.setblocking(False)
        logger.info("Layanan Auto-Discovery UDP SiPIO aktif di port 8888 (probe) & 8889 (beacon).")
    except OSError as e:
        logger.warning(f"UDP responder port 8888 tidak dapat dibuka ({e}); mengandalkan beacon UDP 8889.")
        sock.close()
        return

    try:
        while True:
            try:
                data, addr = sock.recvfrom(1024)
            except BlockingIOError:
                await asyncio.sleep(0.2)
                continue
            except OSError:
                await asyncio.sleep(0.5)
                continue

            msg = data.decode("utf-8", errors="ignore").strip()
            if "SIPIO_DISCOVER" not in msg:
                continue

            lan_ips = get_active_lan_ips()
            matched_ip = _pick_matching_lan_ip(addr[0], lan_ips)
            if not matched_ip:
                continue

            payload = json.dumps({
                "service": "sipio",
                "ip": matched_ip,
                "http_port": 8000,
                "mqtt_port": MQTT_BROKER_PORT,
            }).encode("utf-8")
            try:
                sock.sendto(payload, addr)
                if addr[1] != 8889:
                    sock.sendto(payload, (addr[0], 8889))
                logger.info(f"Auto-Discovery UDP: membalas probe dari {addr[0]} -> {matched_ip}")
            except OSError:
                pass
    except asyncio.CancelledError:
        raise
    finally:
        sock.close()


# -------------------------------------------------------------
# FastAPI Lifespan Context Manager
# -------------------------------------------------------------
@asynccontextmanager
async def lifespan(app: FastAPI):
    global main_event_loop, current_thresholds, has_real_telemetry
    main_event_loop = asyncio.get_running_loop()

    # 0. Initialize SQLite / MySQL Database Tables
    try:
        init_db()
        with SessionLocal() as db_session:
            t = db_session.query(ThresholdModel).filter_by(id=1).first()
            if t:
                current_thresholds = ThresholdsConfig(
                    temp_min=t.temp_min,
                    temp_max=t.temp_max,
                    min_gap_min=t.min_gap_min,
                    default_duration_ms=t.default_duration_ms,
                    offline_after_s=t.offline_after_s,
                    camera_interval_s=t.camera_interval_s
                )
            latest_telem = db_session.query(TelemetryLogModel).order_by(TelemetryLogModel.timestamp.desc()).first()
            if latest_telem:
                current_telemetry.temp = latest_telem.temp
                current_telemetry.level_ok = latest_telem.level_ok
                current_telemetry.rssi = latest_telem.rssi
                current_telemetry.timestamp = latest_telem.timestamp
                has_real_telemetry = True
        logger.info("Database (SQLite/MySQL) berhasil diinisialisasi.")
    except Exception as e:
        logger.error(f"Gagal inisialisasi database: {e}")

    # 1. Start MQTT Client (non-blocking)
    try:
        mqtt_client.connect_async(MQTT_BROKER_HOST, MQTT_BROKER_PORT, 60)
        mqtt_client.loop_start()
        logger.info("Loop latar belakang MQTT dimulai.")
    except Exception as e:
        logger.warning(f"Koneksi broker MQTT tidak dapat diinisiasi ({e}).")

    # 2. Start WebSocket Telemetry Streamer & LAN UDP Auto-Discovery
    telemetry_task = asyncio.create_task(periodic_telemetry_loop())
    beacon_task = asyncio.create_task(sipio_discovery_beacon_loop())
    discover_task = asyncio.create_task(sipio_discovery_responder_loop())
    logger.info("SiPIO FastAPI Backend Siap Menyajikan API & WebSocket.")

    yield

    # Shutdown
    telemetry_task.cancel()
    beacon_task.cancel()
    discover_task.cancel()
    try:
        mqtt_client.loop_stop()
        mqtt_client.disconnect()
    except Exception:
        pass
    logger.info("SiPIO FastAPI Backend Dihentikan.")

# -------------------------------------------------------------
# FastAPI Application Declaration
# -------------------------------------------------------------
app = FastAPI(
    title="SiPIO IoT Backend API & WebSocket Service",
    description="Layanan Backend Terintegrasi untuk Smart Fish Feeder & Pond Monitoring via FastAPI, WebSocket, dan MQTT Broker Bridge.",
    version="1.0.0",
    lifespan=lifespan
)

# CORS Middleware (mendukung Vite dev http://localhost:5173 dan preview http://localhost:4173)
app.add_middleware(
    CORSMiddleware,
    allow_origins=["*"],
    allow_credentials=True,
    allow_methods=["*"],
    allow_headers=["*"],
)

# Mount direktori foto kamera agar dapat diakses statis (misal http://localhost:8000/camera/pond_latest.jpg)
app.mount("/camera", StaticFiles(directory=str(FRONTEND_CAMERA_DIR)), name="camera")

# -------------------------------------------------------------
# REST API Endpoints
# -------------------------------------------------------------

@app.get("/")
def read_root():
    return {
        "app": "SiPIO IoT Backend Service",
        "framework": "FastAPI",
        "database": os.getenv("DATABASE_URL", "sqlite:///./sipio.db").split("://")[0],
        "status": "online",
        "docs_url": "/docs",
        "websocket_url": "/ws/telemetry",
        "mqtt_bridge": {
            "broker": f"{MQTT_BROKER_HOST}:{MQTT_BROKER_PORT}",
            "connected": mqtt_connected
        }
    }

@app.get("/api/health")
def get_health():
    return {
        "status": "ok",
        "system": "SiPIO IoT Backend",
        "uptime_seconds": int(time.time() - start_time),
        "mqtt_connected": mqtt_connected,
        "websocket_clients": len(ws_manager.active_connections),
        "database_type": os.getenv("DATABASE_URL", "sqlite:///./sipio.db").split("://")[0],
        "devices": {
            "feeder_esp8266": {
                "online": current_telemetry.esp_online,
                "rssi": current_telemetry.rssi
            },
            "camera_esp32cam": {
                "online": current_telemetry.cam_online
            }
        }
    }

@app.get("/api/status")
def get_device_status(db: Session = Depends(get_db)):
    """Mengembalikan status terkini perangkat (PRD Section 12)"""
    dev = db.query(DeviceModel).filter_by(id="feeder01").first()
    return {
        "status": "online" if current_telemetry.esp_online else "offline",
        "device_id": "feeder01",
        "name": dev.name if dev else "SiPIO Feeder Kolam 1",
        "esp_online": current_telemetry.esp_online,
        "cam_online": current_telemetry.cam_online,
        "rssi": current_telemetry.rssi,
        "temp": current_telemetry.temp,
        "level_ok": current_telemetry.level_ok,
        "feed_ok": current_telemetry.feed_ok,
        "uptime_seconds": int(time.time() - start_time),
        "mqtt_connected": mqtt_connected,
        "timestamp": current_telemetry.timestamp
    }

@app.get("/api/telemetry")
def get_telemetry(
    from_ts: Optional[int] = Query(None, alias="from", description="Timestamp awal (ms)"),
    to_ts: Optional[int] = Query(None, alias="to", description="Timestamp akhir (ms)"),
    db: Session = Depends(get_db)
):
    """
    Jika query parameter 'from' atau 'to' disertakan, mengembalikan riwayat telemetri (PRD Section 12).
    Jika tanpa parameter, mengembalikan data telemetri terkini.
    """
    if from_ts is not None or to_ts is not None:
        q = db.query(TelemetryLogModel)
        if from_ts is not None:
            q = q.filter(TelemetryLogModel.timestamp >= from_ts)
        if to_ts is not None:
            q = q.filter(TelemetryLogModel.timestamp <= to_ts)
        logs = q.order_by(TelemetryLogModel.timestamp.desc()).limit(200).all()
        return [
            {
                "id": l.id,
                "temp": l.temp,
                "level_ok": l.level_ok,
                "rssi": l.rssi,
                "timestamp": l.timestamp
            }
            for l in logs
        ]
    return current_telemetry

@app.get("/api/telemetry/history")
def get_telemetry_history(
    time_range: Optional[str] = Query("all", alias="range", description="Rentang waktu: '1h', '24h', '7d', atau 'all'"),
    db: Session = Depends(get_db)
):
    """Mengembalikan riwayat tren suhu air DS18B20 dari database MySQL/SQLite untuk grafik dashboard"""
    now_ms = int(time.time() * 1000)
    one_hour_ago = now_ms - (3600 * 1000)
    twenty_four_hours_ago = now_ms - (24 * 3600 * 1000)
    seven_days_ago = now_ms - (7 * 24 * 3600 * 1000)

    # Ambil log dari database urut berdasarkan waktu
    all_logs = db.query(TelemetryLogModel).filter(
        TelemetryLogModel.timestamp >= seven_days_ago
    ).order_by(TelemetryLogModel.timestamp.asc()).all()

    # Helper sampling yang selalu mempertahankan titik terakhir agar grafik menampilkan data terbaru
    def sample_logs(logs_list, max_points, time_fmt="%H:%M"):
        if not logs_list:
            return []
        if len(logs_list) <= max_points:
            selected = logs_list
        else:
            step = (len(logs_list) - 1) / (max_points - 1)
            indices = sorted({round(i * step) for i in range(max_points)})
            selected = [logs_list[i] for i in indices]
        return [
            {
                "time": time.strftime(time_fmt, time.localtime(l.timestamp / 1000)),
                "temp": round(l.temp, 1)
            }
            for l in selected
        ]

    # 1. 1 Jam Terakhir (1h) - tampilkan detail hingga 12 titik terbaru
    logs_1h = [l for l in all_logs if l.timestamp >= one_hour_ago]
    data_1h = sample_logs(logs_1h, 12, "%H:%M")

    # 2. 24 Jam Terakhir (24h)
    logs_24h = [l for l in all_logs if l.timestamp >= twenty_four_hours_ago]
    data_24h = sample_logs(logs_24h, 12, "%H:%M")

    # 3. 7 Hari Terakhir (7d)
    data_7d = []
    day_map = {
        "Monday": "Senin", "Tuesday": "Selasa", "Wednesday": "Rabu",
        "Thursday": "Kamis", "Friday": "Jumat", "Saturday": "Sabtu", "Sunday": "Minggu"
    }
    daily_groups = {}
    for l in all_logs:
        t_struct = time.localtime(l.timestamp / 1000)
        day_name = day_map.get(time.strftime("%A", t_struct), time.strftime("%A", t_struct))
        day_key = (time.strftime("%Y-%m-%d", t_struct), day_name)
        daily_groups.setdefault(day_key, []).append(l.temp)

    for (date_str, day_name), temps in list(daily_groups.items())[-7:]:
        avg_t = round(sum(temps) / len(temps), 1)
        data_7d.append({
            "time": day_name,
            "temp": avg_t
        })

    response_payload = {
        "1h": data_1h,
        "24h": data_24h,
        "7d": data_7d
    }

    if time_range and time_range in response_payload:
        return response_payload[time_range]
    return response_payload

@app.post("/api/feed")
async def trigger_feeding(req: FeedRequest, db: Session = Depends(get_db)):
    global last_feed_epoch_s, last_remote_feed_epoch_s

    # Proteksi 1: Sensor Level Air (PRD Section 11 & 13)
    if not current_telemetry.level_ok:
        skipped_log = FeedLogModel(
            timestamp_str=time.strftime("%d %b %Y %H:%M:%S"),
            source=req.source,
            duration_ms=req.duration_ms,
            result="skipped",
            reason="Gagal: Level air kolam terdeteksi di bawah batas aman (Float Switch GPIO14)"
        )
        db.add(skipped_log)
        db.commit()
        db.refresh(skipped_log)

        log_entry = {
            "id": skipped_log.id,
            "timestamp": skipped_log.timestamp_str,
            "source": skipped_log.source,
            "duration_ms": skipped_log.duration_ms,
            "result": skipped_log.result,
            "reason": skipped_log.reason
        }
        
        await ws_manager.broadcast({
            "type": "feed_event",
            "data": log_entry
        })
        
        raise HTTPException(
            status_code=status.HTTP_400_BAD_REQUEST,
            detail="Pemberian pakan ditolak: Level air kolam rendah (Proteksi keselamatan aktif)."
        )

    # Proteksi 2: Jeda Minimal Antar Pakan 30 Menit untuk jadwal otomatis (pakan manual bebas kapan saja)
    min_gap_sec = current_thresholds.min_gap_min * 60
    time_since_last_feed = time.time() - last_feed_epoch_s
    is_manual_feed = req.bypass_cooldown or ("manual" in req.source.lower())
    if last_feed_epoch_s > 0 and time_since_last_feed < min_gap_sec and not is_manual_feed:
        rem_sec = int(min_gap_sec - time_since_last_feed)
        rem_min = rem_sec // 60
        rem_s = rem_sec % 60

        skipped_log = FeedLogModel(
            timestamp_str=time.strftime("%d %b %Y %H:%M:%S"),
            source=req.source,
            duration_ms=req.duration_ms,
            result="skipped",
            reason=f"Ditolak: Jeda 30 menit antar pakan belum terpenuhi ({rem_min}m {rem_s}s tersisa)"
        )
        db.add(skipped_log)
        db.commit()
        db.refresh(skipped_log)

        log_entry = {
            "id": skipped_log.id,
            "timestamp": skipped_log.timestamp_str,
            "source": skipped_log.source,
            "duration_ms": skipped_log.duration_ms,
            "result": skipped_log.result,
            "reason": skipped_log.reason
        }
        await ws_manager.broadcast({
            "type": "feed_event",
            "data": log_entry
        })

        raise HTTPException(
            status_code=status.HTTP_400_BAD_REQUEST,
            detail=f"Pemberian pakan ditolak: Jeda minimal {current_thresholds.min_gap_min} menit antar pakan belum terpenuhi. Sisa waktu pengaman: {rem_min} menit {rem_s} detik."
        )

    # Kirim perintah putar servo ke broker MQTT jika terhubung
    payload = json.dumps({
        "action": "feed",
        "duration_ms": req.duration_ms,
        "timestamp": int(time.time() * 1000)
    })
    
    if mqtt_connected:
        mqtt_client.publish(TOPIC_FEED_CMD, payload, qos=1)
        logger.info(f"Published feed command to MQTT: {payload}")

    # Catat audit trail pakan sukses ke Database
    done_log = FeedLogModel(
        timestamp_str=time.strftime("%d %b %Y %H:%M:%S"),
        source=req.source,
        duration_ms=req.duration_ms,
        result="done",
        reason=f"Selesai: Servo berputar {req.duration_ms}ms tepat waktu"
    )
    db.add(done_log)
    db.commit()
    db.refresh(done_log)

    # Perbarui epoch waktu pakan terakhir & remote feed untuk dedup konfirmasi MQTT
    now_sec = time.time()
    last_feed_epoch_s = now_sec
    last_remote_feed_epoch_s = now_sec

    log_entry = {
        "id": done_log.id,
        "timestamp": done_log.timestamp_str,
        "source": done_log.source,
        "duration_ms": done_log.duration_ms,
        "result": done_log.result,
        "reason": done_log.reason
    }

    # Siarkan event pakan ke seluruh frontend PWA secara realtime
    await ws_manager.broadcast({
        "type": "feed_event",
        "data": log_entry
    })

    return {
        "success": True,
        "message": f"Perintah pakan {req.duration_ms}ms berhasil dikirim ke feeder",
        "log": log_entry
    }

@app.post("/api/feed/reset-cooldown")
def reset_feed_cooldown():
    """Mereset jeda waktu pengaman 30 menit untuk keperluan pengujian simulasi"""
    global last_feed_epoch_s
    last_feed_epoch_s = 0.0
    return {"success": True, "message": "Jeda pengaman 30 menit berhasil direset untuk pengujian"}

# -------------------------------------------------------------
# ESP32-CAM Snapshot Endpoints
# -------------------------------------------------------------
def cleanup_old_snapshots(max_total: int = 10):
    """Pembersihan otomatis snapshot lama (simpan maksimal 10 foto arsip terbaru tanpa menghapus foto yang sedang disimpan)"""
    try:
        for folder in [FRONTEND_CAMERA_DIR, BACKEND_STATIC_CAMERA_DIR]:
            if not folder.exists():
                continue
            archives = sorted(
                [
                    p for p in folder.glob("*.jpg")
                    if p.name not in ["pond_latest.jpg", "hopper_latest.jpg"]
                ],
                key=lambda item: item.stat().st_mtime,
                reverse=True
            )
            for stale in archives[max_total:]:
                stale.unlink(missing_ok=True)
                logger.info(f"Snapshot lama (>10 terbaru) dihapus: {stale.name}")
    except Exception as e:
        logger.warning(f"Gagal membersihkan snapshot lama: {e}")


@app.post("/api/camera/upload")
async def upload_camera_image(
    file: UploadFile = File(..., description="File foto JPEG dari ESP32-CAM"),
    area: str = Form("kolam", description="Area pemantauan: 'kolam' (permukaan kolam) atau 'hopper' (wadah pakan)"),
    db: Session = Depends(get_db)
):
    """
    Menerima unggahan foto snapshot dari ESP32-CAM secara periodik atau on-demand.
    Menyimpan foto terbaru + arsip unik, mencatat ke tabel camera_snapshots (PRD B-10 & 13.1), dan broadcast WebSocket.
    """
    allowed_exts = (".jpg", ".jpeg", ".png")
    is_valid_type = (file.content_type in ["image/jpeg", "image/jpg", "image/png"]) or any(
        file.filename.lower().endswith(ext) for ext in allowed_exts
    )
    if not is_valid_type:
        raise HTTPException(
            status_code=status.HTTP_400_BAD_REQUEST,
            detail=f"Format file tidak didukung ({file.content_type}). Harap unggah format JPEG/PNG."
        )

    area_clean = "hopper" if "hopper" in area.lower() else "kolam"
    target_filename = "hopper_latest.jpg" if area_clean == "hopper" else "pond_latest.jpg"
    now_ms = int(time.time() * 1000)
    archive_prefix = "hopper" if area_clean == "hopper" else "pond"
    archive_filename = f"{archive_prefix}_{now_ms}.jpg"

    contents = await file.read()
    if len(contents) == 0:
        raise HTTPException(
            status_code=status.HTTP_400_BAD_REQUEST,
            detail="File foto kosong (0 bytes)."
        )

    # Simpan foto live terbaru & salinan arsip unik ke frontend/public/camera/
    dest_frontend = FRONTEND_CAMERA_DIR / target_filename
    with open(dest_frontend, "wb") as f:
        f.write(contents)

    dest_archive_frontend = FRONTEND_CAMERA_DIR / archive_filename
    with open(dest_archive_frontend, "wb") as f:
        f.write(contents)

    # Salin ke backend/static/camera/ sebagai arsip
    dest_backend = BACKEND_STATIC_CAMERA_DIR / target_filename
    dest_archive_backend = BACKEND_STATIC_CAMERA_DIR / archive_filename
    try:
        with open(dest_backend, "wb") as f:
            f.write(contents)
        with open(dest_archive_backend, "wb") as f:
            f.write(contents)
    except Exception as e:
        logger.warning(f"Gagal menyalin foto ke arsip backend: {e}")

    # Pertahankan riwayat foto yang sudah ada dan simpan maksimal 10 foto terbaru
    try:
        snap = CameraSnapshotModel(
            device_id="feeder01",
            ts=time.strftime("%Y-%m-%d %H:%M:%S"),
            area=area_clean,
            image_path=f"/camera/{archive_filename}",
            size_bytes=len(contents)
        )
        db.add(snap)
        db.commit()

        all_snaps = db.query(CameraSnapshotModel).order_by(CameraSnapshotModel.id.desc()).all()
        for old_snap in all_snaps[10:]:
            old_name = Path(old_snap.image_path or "").name
            if old_name and old_name not in ["pond_latest.jpg", "hopper_latest.jpg"]:
                for folder in [FRONTEND_CAMERA_DIR, BACKEND_STATIC_CAMERA_DIR]:
                    (folder / old_name).unlink(missing_ok=True)
            db.delete(old_snap)
        if len(all_snaps) > 10:
            db.commit()
    except Exception as db_err:
        logger.warning(f"Gagal mencatat snapshot ke DB: {db_err}")

    # Jalankan pembersihan berkala (simpan maks 10 arsip terbaru)
    cleanup_old_snapshots(max_total=10)

    # Set status modul kamera online
    global cam_last_seen_ms
    current_telemetry.cam_online = True
    cam_last_seen_ms = now_ms
    time_str = time.strftime("%H:%M WIB")
    img_url = f"/camera/{target_filename}?t={now_ms}"
    history_url = f"/camera/{archive_filename}"

    # Siarkan event foto baru via WebSocket ke seluruh dashboard client
    await ws_manager.broadcast({
        "type": "camera_updated",
        "data": {
            "area": area_clean,
            "filename": target_filename,
            "url": img_url,
            "history_url": history_url,
            "size_bytes": len(contents),
            "timestamp": now_ms,
            "timestamp_str": time_str
        }
    })

    logger.info(f"Foto ESP32-CAM ({area_clean}) diterima: {len(contents)} bytes -> {target_filename}")

    return {
        "success": True,
        "message": f"Foto {area_clean} berhasil diunggah dan diperbarui",
        "data": {
            "area": area_clean,
            "filename": target_filename,
            "url": img_url,
            "history_url": history_url,
            "size_bytes": len(contents),
            "timestamp_str": time_str
        }
    }

@app.get("/api/camera/latest")
def get_latest_camera_status(area: Optional[str] = Query(None, description="Filter area: 'kolam' atau 'hopper'")):
    """Mengembalikan status foto terbaru dari kedua area pemantauan atau area tertentu (PRD B-11)"""
    kolam_path = FRONTEND_CAMERA_DIR / "pond_latest.jpg"
    hopper_path = FRONTEND_CAMERA_DIR / "hopper_latest.jpg"

    def get_info(path, area_name, default_title):
        if path.exists():
            mtime = os.path.getmtime(path)
            return {
                "exists": True,
                "area": area_name,
                "title": default_title,
                "url": f"/camera/{path.name}?t={int(mtime*1000)}",
                "size_bytes": os.path.getsize(path),
                "updated_at": time.strftime("%d %b %Y %H:%M WIB", time.localtime(mtime))
            }
        return {
            "exists": False,
            "area": area_name,
            "title": default_title,
            "url": f"/camera/{path.name}",
            "size_bytes": 0,
            "updated_at": "Belum ada foto"
        }

    if area:
        area_clean = "hopper" if "hopper" in area.lower() else "kolam"
        target_path = hopper_path if area_clean == "hopper" else kolam_path
        title = "Wadah Pakan Pelet (Hopper)" if area_clean == "hopper" else "Area Permukaan Kolam Ikan"
        return {
            "cam_online": current_telemetry.cam_online,
            "area": area_clean,
            "snapshot": get_info(target_path, area_clean, title)
        }

    return {
        "cam_online": current_telemetry.cam_online,
        "kolam": get_info(kolam_path, "kolam", "Area Permukaan Kolam Ikan"),
        "hopper": get_info(hopper_path, "hopper", "Wadah Pakan Pelet (Hopper)")
    }


class CameraCaptureRequest(BaseModel):
    area: str = Field("kolam")
    flash: bool = Field(False)


class CameraServoMoveRequest(BaseModel):
    area: str = Field("kolam")


@app.post("/api/camera/move")
async def request_camera_servo_move(req: CameraServoMoveRequest):
    """Mengarahkan servo pan ESP32-CAM ke area target ('kolam' atau 'hopper')"""
    global pending_camera_move, camera_servo_busy, camera_servo_target, camera_servo_busy_until_ms
    area_clean = "hopper" if "hopper" in req.area.lower() else "kolam"
    now_ms = int(time.time() * 1000)
    pending_camera_move = {
        "id": now_ms,
        "area": area_clean,
        "requested_at": now_ms
    }
    camera_servo_busy = True
    camera_servo_target = area_clean
    camera_servo_busy_until_ms = now_ms + 4000

    if mqtt_connected:
        mqtt_client.publish(
            "fish/feeder01/cam/cmd",
            json.dumps({"action": "move", "area": area_clean}),
            qos=1
        )

    await ws_manager.broadcast({
        "type": "camera_servo",
        "moving": True,
        "area": area_clean,
        "cam_online": current_telemetry.cam_online,
        "timestamp": now_ms
    })

    logger.info(f"Perintah arahkan servo kamera diterima dari Web (area={area_clean})")
    return {
        "success": True,
        "moving": True,
        "cam_online": current_telemetry.cam_online,
        "area": area_clean,
        "message": f"Perintah arahkan servo ke {area_clean} dikirim"
    }


@app.post("/api/camera/servo-ack")
async def acknowledge_camera_servo_move(req: CameraServoMoveRequest):
    """Diterima dari ESP32-CAM saat servo pan selesai bergerak ke sudut target"""
    global camera_servo_busy, camera_servo_target, camera_servo_busy_until_ms, cam_last_seen_ms
    area_clean = "hopper" if "hopper" in req.area.lower() else "kolam"
    now_ms = int(time.time() * 1000)
    cam_last_seen_ms = now_ms
    current_telemetry.cam_online = True
    camera_servo_busy = False
    camera_servo_target = area_clean
    camera_servo_busy_until_ms = 0

    await ws_manager.broadcast({
        "type": "camera_servo",
        "moving": False,
        "area": area_clean,
        "cam_online": True,
        "timestamp": now_ms
    })

    logger.info(f"Servo ESP32-CAM selesai mengarah ke area={area_clean}")
    return {"success": True, "moving": False, "area": area_clean}


@app.get("/api/camera/servo-status")
def get_camera_servo_status():
    """Status pergerakan servo pan ESP32-CAM saat ini"""
    global camera_servo_busy
    now_ms = int(time.time() * 1000)
    if camera_servo_busy and now_ms >= camera_servo_busy_until_ms:
        camera_servo_busy = False
    return {
        "moving": camera_servo_busy,
        "area": camera_servo_target,
        "cam_online": current_telemetry.cam_online
    }


@app.post("/api/camera/capture")
async def request_camera_capture(req: CameraCaptureRequest):
    """Menerima perintah jepret dari Web Dashboard untuk diteruskan ke ESP32-CAM"""
    global pending_camera_capture, pending_camera_move
    area_clean = "hopper" if "hopper" in req.area.lower() else "kolam"
    now_ms = int(time.time() * 1000)
    pending_camera_move = None
    pending_camera_capture = {
        "id": now_ms,
        "area": area_clean,
        "flash": bool(req.flash),
        "requested_at": now_ms
    }

    if mqtt_connected:
        mqtt_client.publish(
            "fish/feeder01/cam/cmd",
            json.dumps({"action": "capture", "area": area_clean, "flash": bool(req.flash)}),
            qos=1
        )

    logger.info(f"Perintah jepret kamera diterima dari Web (area={area_clean}, flash={req.flash})")
    return {
        "success": True,
        "cam_online": current_telemetry.cam_online,
        "area": area_clean,
        "message": "Perintah jepret dikirim ke ESP32-CAM"
    }


@app.get("/api/camera/poll")
async def poll_camera_command():
    """Endpoint polling ringan untuk ESP32-CAM (heartbeat online + ambil perintah jepret/servo)"""
    global cam_last_seen_ms, pending_camera_capture, pending_camera_move
    now_ms = int(time.time() * 1000)
    was_offline = not current_telemetry.cam_online
    current_telemetry.cam_online = True
    cam_last_seen_ms = now_ms

    if was_offline:
        await ws_manager.broadcast({
            "type": "telemetry",
            "data": current_telemetry.model_dump(),
            "mqtt_connected": mqtt_connected,
            "has_real_telemetry": has_real_telemetry
        })

    if pending_camera_capture:
        age_ms = now_ms - int(pending_camera_capture.get("requested_at", 0))
        cmd = pending_camera_capture
        pending_camera_capture = None
        pending_camera_move = None
        if age_ms <= 30000:
            return {
                "capture": True,
                "area": cmd.get("area", "kolam"),
                "flash": bool(cmd.get("flash", False))
            }

    if pending_camera_move:
        age_ms = now_ms - int(pending_camera_move.get("requested_at", 0))
        move_cmd = pending_camera_move
        pending_camera_move = None
        if age_ms <= 15000:
            return {
                "capture": False,
                "move": True,
                "area": move_cmd.get("area", "kolam")
            }

    return {"capture": False, "move": False}


@app.get("/api/camera/history")
def get_camera_history(
    area: Optional[str] = Query(None, description="Filter area: 'kolam' atau 'hopper'"),
    limit: int = Query(10, ge=1, le=50),
    db: Session = Depends(get_db)
):
    """Mengembalikan riwayat tangkapan foto ESP32-CAM dari database"""
    q = db.query(CameraSnapshotModel)
    if area:
        area_clean = "hopper" if "hopper" in area.lower() else "kolam"
        q = q.filter(CameraSnapshotModel.area == area_clean)

    rows = q.order_by(CameraSnapshotModel.id.desc()).limit(limit).all()
    items = []
    for row in rows:
        path_str = row.image_path or ""
        filename = Path(path_str).name
        if not filename:
            continue
        file_on_disk = FRONTEND_CAMERA_DIR / filename
        if not file_on_disk.exists():
            continue
        try:
            ts_struct = time.strptime(row.ts, "%Y-%m-%d %H:%M:%S")
            ts_ms = int(time.mktime(ts_struct) * 1000)
        except Exception:
            ts_ms = int(file_on_disk.stat().st_mtime * 1000)

        items.append({
            "id": row.id,
            "area": row.area,
            "src": f"/camera/{filename}",
            "label": "Live Upload",
            "timestamp": ts_ms,
            "size_bytes": row.size_bytes
        })
    return items


@app.delete("/api/camera/history")
def clear_camera_history(
    area: Optional[str] = Query(None, description="Filter area: 'kolam' atau 'hopper'"),
    db: Session = Depends(get_db)
):
    """Menghapus riwayat snapshot kamera dari database (dan arsip non-latest)"""
    q = db.query(CameraSnapshotModel)
    if area:
        area_clean = "hopper" if "hopper" in area.lower() else "kolam"
        q = q.filter(CameraSnapshotModel.area == area_clean)

    rows = q.all()
    for row in rows:
        filename = Path(row.image_path or "").name
        if filename and filename not in ["pond_latest.jpg", "hopper_latest.jpg"]:
            for folder in [FRONTEND_CAMERA_DIR, BACKEND_STATIC_CAMERA_DIR]:
                (folder / filename).unlink(missing_ok=True)
    deleted_count = q.delete(synchronize_session=False)
    db.commit()
    return {"success": True, "deleted": deleted_count}


@app.delete("/api/camera/history/{snap_id}")
def delete_camera_snapshot(snap_id: int, db: Session = Depends(get_db)):
    """Menghapus satu entri riwayat snapshot kamera berdasarkan ID"""
    row = db.query(CameraSnapshotModel).filter(CameraSnapshotModel.id == snap_id).first()
    if not row:
        raise HTTPException(status_code=404, detail="Snapshot tidak ditemukan")

    filename = Path(row.image_path or "").name
    if filename and filename not in ["pond_latest.jpg", "hopper_latest.jpg"]:
        for folder in [FRONTEND_CAMERA_DIR, BACKEND_STATIC_CAMERA_DIR]:
            (folder / filename).unlink(missing_ok=True)

    db.delete(row)
    db.commit()
    return {"success": True, "id": snap_id}

@app.get("/api/schedules", response_model=List[ScheduleItem])
def get_schedules(db: Session = Depends(get_db)):
    rows = db.query(ScheduleModel).all()
    return [
        ScheduleItem(
            id=r.id,
            time=r.time,
            duration_ms=r.duration_ms,
            days=r.days,
            enabled=r.enabled,
            synced=r.synced
        )
        for r in rows
    ]

@app.post("/api/schedules", response_model=ScheduleItem, status_code=status.HTTP_201_CREATED)
async def create_schedule(item: ScheduleCreate, db: Session = Depends(get_db)):
    new_schedule = ScheduleModel(
        time=item.time,
        duration_ms=item.duration_ms,
        days=item.days,
        enabled=True,
        synced=True
    )
    db.add(new_schedule)
    db.commit()
    db.refresh(new_schedule)

    # Sinkronisasi ke MQTT LittleFS topic
    all_schedules = [
        {"id": r.id, "time": r.time, "duration_ms": r.duration_ms, "days": r.days, "enabled": r.enabled}
        for r in db.query(ScheduleModel).all()
    ]
    if mqtt_connected:
        mqtt_client.publish(TOPIC_SCHEDULES, json.dumps(all_schedules), retain=True)

    await ws_manager.broadcast({
        "type": "schedules_updated",
        "data": all_schedules
    })

    return ScheduleItem(
        id=new_schedule.id,
        time=new_schedule.time,
        duration_ms=new_schedule.duration_ms,
        days=new_schedule.days,
        enabled=new_schedule.enabled,
        synced=new_schedule.synced
    )

@app.put("/api/schedules/{schedule_id}")
async def update_schedule(schedule_id: int, updated: dict, db: Session = Depends(get_db)):
    sched = db.query(ScheduleModel).filter_by(id=schedule_id).first()
    if not sched:
        raise HTTPException(status_code=404, detail="Jadwal tidak ditemukan")

    if "time" in updated:
        sched.time = updated["time"]
    if "duration_ms" in updated:
        sched.duration_ms = int(updated["duration_ms"])
    if "days" in updated:
        sched.days = updated["days"]
    if "enabled" in updated:
        sched.enabled = bool(updated["enabled"])
    if "synced" in updated:
        sched.synced = bool(updated["synced"])

    db.commit()

    all_schedules = [
        {"id": r.id, "time": r.time, "duration_ms": r.duration_ms, "days": r.days, "enabled": r.enabled}
        for r in db.query(ScheduleModel).all()
    ]
    if mqtt_connected:
        mqtt_client.publish(TOPIC_SCHEDULES, json.dumps(all_schedules), retain=True)

    await ws_manager.broadcast({
        "type": "schedules_updated",
        "data": all_schedules
    })

    return {"success": True, "schedule": {"id": sched.id, "time": sched.time, "duration_ms": sched.duration_ms, "days": sched.days, "enabled": sched.enabled}}

@app.delete("/api/schedules/{schedule_id}")
async def delete_schedule(schedule_id: int, db: Session = Depends(get_db)):
    sched = db.query(ScheduleModel).filter_by(id=schedule_id).first()
    if not sched:
        raise HTTPException(status_code=404, detail="Jadwal tidak ditemukan")

    db.delete(sched)
    db.commit()

    all_schedules = [
        {"id": r.id, "time": r.time, "duration_ms": r.duration_ms, "days": r.days, "enabled": r.enabled}
        for r in db.query(ScheduleModel).all()
    ]
    if mqtt_connected:
        mqtt_client.publish(TOPIC_SCHEDULES, json.dumps(all_schedules), retain=True)

    await ws_manager.broadcast({
        "type": "schedules_updated",
        "data": all_schedules
    })
    return {"success": True, "message": f"Jadwal {schedule_id} berhasil dihapus"}

@app.get("/api/thresholds", response_model=ThresholdsConfig)
def get_thresholds(db: Session = Depends(get_db)):
    t = db.query(ThresholdModel).filter_by(id=1).first()
    if t:
        return ThresholdsConfig(
            temp_min=t.temp_min,
            temp_max=t.temp_max,
            min_gap_min=t.min_gap_min,
            default_duration_ms=t.default_duration_ms,
            offline_after_s=t.offline_after_s,
            camera_interval_s=t.camera_interval_s
        )
    return current_thresholds

@app.put("/api/thresholds")
async def update_thresholds(cfg: ThresholdsConfig, db: Session = Depends(get_db)):
    global current_thresholds
    t = db.query(ThresholdModel).filter_by(id=1).first()
    if not t:
        t = ThresholdModel(id=1)
        db.add(t)

    t.temp_min = cfg.temp_min
    t.temp_max = cfg.temp_max
    t.min_gap_min = cfg.min_gap_min
    t.default_duration_ms = cfg.default_duration_ms
    t.offline_after_s = cfg.offline_after_s
    t.camera_interval_s = cfg.camera_interval_s
    db.commit()

    current_thresholds = cfg

    if mqtt_connected:
        mqtt_payload = json.dumps({
            "temp_min": cfg.temp_min,
            "temp_max": cfg.temp_max,
            "min_gap_min": cfg.min_gap_min
        })
        mqtt_client.publish(TOPIC_THRESHOLDS, mqtt_payload, retain=True)
        logger.info(f"Published updated thresholds to MQTT: {mqtt_payload}")

    await ws_manager.broadcast({
        "type": "thresholds_updated",
        "data": cfg.model_dump()
    })
    return {"success": True, "thresholds": cfg}

@app.get("/api/feed/logs")
@app.get("/api/logs")
def get_logs(db: Session = Depends(get_db)):
    """Mengembalikan riwayat log pemberian pakan (PRD Section 12)"""
    logs = db.query(FeedLogModel).order_by(FeedLogModel.id.desc()).limit(50).all()
    return [
        {
            "id": l.id,
            "timestamp": l.timestamp_str,
            "source": l.source,
            "duration_ms": l.duration_ms,
            "result": l.result,
            "reason": l.reason
        }
        for l in logs
    ]

# -------------------------------------------------------------
# Alerts API Endpoints (PRD Section 13 & B-07)
# -------------------------------------------------------------
@app.get("/api/alerts")
def get_alerts(db: Session = Depends(get_db)):
    """Mengembalikan riwayat peringatan keselamatan kolam (PRD B-07)"""
    alerts = db.query(AlertModel).order_by(AlertModel.id.desc()).limit(30).all()
    return [
        {
            "id": a.id,
            "device_id": a.device_id,
            "ts": a.ts,
            "type": a.alert_type,
            "message": a.message,
            "acknowledged": a.acknowledged
        }
        for a in alerts
    ]

@app.put("/api/alerts/{alert_id}/ack")
def acknowledge_alert(alert_id: int, db: Session = Depends(get_db)):
    """Menandai alert telah dilihat (acknowledged)"""
    alt = db.query(AlertModel).filter_by(id=alert_id).first()
    if not alt:
        raise HTTPException(status_code=404, detail="Alert tidak ditemukan")
    alt.acknowledged = True
    db.commit()
    return {"success": True, "message": f"Alert #{alert_id} berhasil diakui"}

# -------------------------------------------------------------
# WebSocket Real-Time Endpoint (PRD Section 12: WS /ws)
# -------------------------------------------------------------
@app.websocket("/ws")
@app.websocket("/ws/telemetry")
async def websocket_telemetry_endpoint(websocket: WebSocket):
    await ws_manager.connect(websocket)
    try:
        while True:
            # Mendengarkan perintah realtime dari client (misal: trigger feed atau ping)
            data_text = await websocket.receive_text()
            try:
                msg = json.loads(data_text)
                action = msg.get("action")
                
                if action == "ping":
                    await websocket.send_json({"type": "pong", "time": time.time()})
                elif action == "feed":
                    duration = int(msg.get("duration_ms", 2000))
                    if current_telemetry.level_ok:
                        if mqtt_connected:
                            mqtt_payload = json.dumps({
                                "action": "feed",
                                "duration_ms": duration,
                                "timestamp": int(time.time() * 1000)
                            })
                            mqtt_client.publish(TOPIC_FEED_CMD, mqtt_payload, qos=1)
                        with SessionLocal() as db_session:
                            done_log = FeedLogModel(
                                timestamp_str=time.strftime("%d %b %Y %H:%M:%S"),
                                source="Manual (WebSocket PWA)",
                                duration_ms=duration,
                                result="done",
                                reason=f"Selesai: Servo berputar {duration}ms via WS"
                            )
                            db_session.add(done_log)
                            db_session.commit()
                            db_session.refresh(done_log)
                            log_entry = {
                                "id": done_log.id,
                                "timestamp": done_log.timestamp_str,
                                "source": done_log.source,
                                "duration_ms": done_log.duration_ms,
                                "result": done_log.result,
                                "reason": done_log.reason
                            }
                        await ws_manager.broadcast({
                            "type": "feed_event",
                            "data": log_entry
                        })
                    else:
                        await websocket.send_json({
                            "type": "error",
                            "message": "Level air kolam terlalu rendah. Pakan dibatalkan."
                        })
            except json.JSONDecodeError:
                pass
    except WebSocketDisconnect:
        ws_manager.disconnect(websocket)
    except Exception as e:
        logger.error(f"WebSocket exception: {e}")
        ws_manager.disconnect(websocket)


# -------------------------------------------------------------
# Authentication (Register, Login, Token Verification)
# -------------------------------------------------------------
AUTH_SECRET_KEY = os.getenv("SIPIO_SECRET_KEY", "sipio-local-dev-secret-change-in-prod")
AUTH_TOKEN_TTL_SECONDS = 7 * 24 * 3600


class RegisterRequest(BaseModel):
    name: str = Field(..., min_length=2, max_length=100)
    email: str = Field(..., min_length=5, max_length=120)
    password: str = Field(..., min_length=6, max_length=128)


class LoginRequest(BaseModel):
    email: str = Field(..., min_length=5, max_length=120)
    password: str = Field(..., min_length=1, max_length=128)


def hash_password(password: str) -> str:
    salt = secrets.token_hex(16)
    digest = hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"), salt.encode("utf-8"), 100_000).hex()
    return f"{salt}${digest}"


def verify_password(password: str, stored_hash: str) -> bool:
    try:
        salt, expected_digest = stored_hash.split("$", 1)
    except ValueError:
        return False
    actual_digest = hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"), salt.encode("utf-8"), 100_000).hex()
    return hmac.compare_digest(actual_digest, expected_digest)


def _b64url_encode(data: bytes) -> str:
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode("ascii")


def _b64url_decode(data: str) -> bytes:
    padding = "=" * (-len(data) % 4)
    return base64.urlsafe_b64decode(data + padding)


def create_access_token(user: UserModel) -> str:
    header = _b64url_encode(json.dumps({"alg": "HS256", "typ": "JWT"}, separators=(",", ":")).encode("utf-8"))
    payload = _b64url_encode(json.dumps({
        "sub": str(user.id),
        "email": user.email,
        "role": user.role,
        "exp": int(time.time()) + AUTH_TOKEN_TTL_SECONDS
    }, separators=(",", ":")).encode("utf-8"))
    signing_input = f"{header}.{payload}".encode("ascii")
    sig = hmac.new(AUTH_SECRET_KEY.encode("utf-8"), signing_input, hashlib.sha256).digest()
    return f"{header}.{payload}.{_b64url_encode(sig)}"


def decode_access_token(token: str) -> dict:
    try:
        header_b64, payload_b64, sig_b64 = token.split(".", 2)
    except ValueError:
        raise HTTPException(status_code=status.HTTP_401_UNAUTHORIZED, detail="Format token tidak valid.")

    signing_input = f"{header_b64}.{payload_b64}".encode("ascii")
    expected_sig = hmac.new(AUTH_SECRET_KEY.encode("utf-8"), signing_input, hashlib.sha256).digest()
    try:
        actual_sig = _b64url_decode(sig_b64)
        payload = json.loads(_b64url_decode(payload_b64).decode("utf-8"))
    except Exception:
        raise HTTPException(status_code=status.HTTP_401_UNAUTHORIZED, detail="Token tidak dapat dibaca.")

    if not hmac.compare_digest(actual_sig, expected_sig):
        raise HTTPException(status_code=status.HTTP_401_UNAUTHORIZED, detail="Tanda tangan token tidak valid.")

    if int(payload.get("exp", 0)) < int(time.time()):
        raise HTTPException(status_code=status.HTTP_401_UNAUTHORIZED, detail="Sesi login telah berakhir. Silakan masuk kembali.")

    return payload


def _serialize_user(user: UserModel) -> dict:
    return {
        "id": user.id,
        "name": user.name,
        "email": user.email,
        "role": user.role,
        "created_at": user.created_at
    }


def get_current_user(
    authorization: Optional[str] = Header(default=None),
    db: Session = Depends(get_db)
) -> UserModel:
    if not authorization or not authorization.lower().startswith("bearer "):
        raise HTTPException(status_code=status.HTTP_401_UNAUTHORIZED, detail="Autentikasi diperlukan.")
    token = authorization.split(" ", 1)[1].strip()
    payload = decode_access_token(token)
    user_id = payload.get("sub")
    if not user_id or not str(user_id).isdigit():
        raise HTTPException(status_code=status.HTTP_401_UNAUTHORIZED, detail="Token pengguna tidak valid.")
    user = db.query(UserModel).filter(UserModel.id == int(user_id)).first()
    if not user:
        raise HTTPException(status_code=status.HTTP_401_UNAUTHORIZED, detail="Pengguna tidak ditemukan.")
    return user


@app.post("/api/auth/register", status_code=status.HTTP_201_CREATED)
async def register_user(req: RegisterRequest, db: Session = Depends(get_db)):
    clean_name = req.name.strip()
    clean_email = req.email.strip().lower()
    if not clean_name:
        raise HTTPException(status_code=400, detail="Nama lengkap wajib diisi.")
    if "@" not in clean_email or "." not in clean_email.split("@")[-1]:
        raise HTTPException(status_code=400, detail="Format email tidak valid.")

    existing = db.query(UserModel).filter(UserModel.email == clean_email).first()
    if existing:
        raise HTTPException(status_code=409, detail="Email sudah terdaftar. Silakan masuk menggunakan akun Anda.")

    new_user = UserModel(
        name=clean_name,
        email=clean_email,
        password_hash=hash_password(req.password),
        role="operator"
    )
    db.add(new_user)
    db.commit()
    db.refresh(new_user)

    token = create_access_token(new_user)
    logger.info(f"Akun baru terdaftar: {clean_email}")
    return {
        "access_token": token,
        "token_type": "bearer",
        "user": _serialize_user(new_user)
    }


@app.post("/api/auth/login")
async def login_user(req: LoginRequest, db: Session = Depends(get_db)):
    clean_email = req.email.strip().lower()
    user = db.query(UserModel).filter(UserModel.email == clean_email).first()
    if not user or not verify_password(req.password, user.password_hash):
        raise HTTPException(status_code=401, detail="Email atau kata sandi salah.")

    token = create_access_token(user)
    return {
        "access_token": token,
        "token_type": "bearer",
        "user": _serialize_user(user)
    }


@app.get("/api/auth/me")
async def get_auth_me(current_user: UserModel = Depends(get_current_user)):
    return {"user": _serialize_user(current_user)}
