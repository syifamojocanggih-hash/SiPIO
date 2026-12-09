import React, { useState, useEffect } from 'react'
import {
  Settings,
  Sliders,
  ShieldCheck,
  Save,
  RotateCcw,
  Sun,
  Wifi,
  CheckCircle2,
  Database,
  Bell,
  Volume2,
  LogOut,
  User
} from 'lucide-react'
import { WS_URL } from '../services/api'

export function SettingsPage({
  thresholds,
  onSaveThresholds,
  theme,
  toggleTheme,
  contrast = 'normal',
  toggleContrast,
  espStatus,
  camStatus,
  backendConnection,
  onResetCooldown,
  onResetData,
  triggerHaptic,
  alertPrefs,
  notifPermission,
  onToggleBrowserNotif,
  onToggleSoundAlert,
  onTestAlertNotification,
  authUser,
  onLogout
}) {
  const [formData, setFormData] = useState({ ...thresholds })
  const [saveSuccess, setSaveSuccess] = useState(false)

  useEffect(() => {
    setFormData({ ...thresholds })
  }, [thresholds])

  const handleChange = (field, value) => {
    setFormData((prev) => ({
      ...prev,
      [field]: Number(value)
    }))
  }

  const handleSubmit = (e) => {
    e.preventDefault()
    if (formData.temp_min >= formData.temp_max) {
      alert('Batas bawah suhu harus lebih kecil dari batas atas suhu.')
      return
    }
    if (triggerHaptic) triggerHaptic(50)
    onSaveThresholds(formData)
    setSaveSuccess(true)
    setTimeout(() => setSaveSuccess(false), 3000)
  }

  return (
    <div className="page-view animate-fade-in" id="page-settings">
      {/* 1. Page Header */}
      <div className="page-header">
        <div className="page-header-text">
          <div className="page-title-row">
            <div className="page-icon-badge settings">
              <Settings size={20} />
            </div>
            <h1 className="page-title">Konfigurasi Sistem SiPIO</h1>
          </div>
          <p className="page-subtitle">
            Konfigurasi ambang batas alarm suhu air, durasi dispenser pakan, notifikasi darurat, serta preferensi tema
          </p>
        </div>

        {saveSuccess && (
          <div className="save-success-toast">
            <CheckCircle2 size={16} />
            <span>Pengaturan berhasil disimpan!</span>
          </div>
        )}
      </div>

      <form onSubmit={handleSubmit} className="settings-page-form">
        {/* Section 1: Ambang Batas Sensor & Keamanan */}
        <div className="card settings-card">
          <div className="card-header">
            <div>
              <h2 className="card-title">
                <Sliders size={18} className="text-cyan" />
                Ambang Batas Suhu Air
              </h2>
              <p className="card-subtitle">
                Alarm peringatan otomatis akan dipicu jika suhu air kolam melewati batas ini
              </p>
            </div>
          </div>

          <div className="settings-grid-cols">
            <div className="form-group">
              <label className="form-label" htmlFor="set_temp_min">
                Batas Bawah Suhu (°C):
              </label>
              <input
                id="set_temp_min"
                type="number"
                step="0.5"
                className="form-input"
                value={formData.temp_min}
                onChange={(e) => handleChange('temp_min', e.target.value)}
                required
              />
              <span className="form-help-text">Rekomendasi: 24.0°C untuk ikan tropis air tawar</span>
            </div>

            <div className="form-group">
              <label className="form-label" htmlFor="set_temp_max">
                Batas Atas Suhu (°C):
              </label>
              <input
                id="set_temp_max"
                type="number"
                step="0.5"
                className="form-input"
                value={formData.temp_max}
                onChange={(e) => handleChange('temp_max', e.target.value)}
                required
              />
              <span className="form-help-text">Rekomendasi: 32.0°C (di atas ini nafsu makan turun drastis)</span>
            </div>
          </div>
        </div>

        {/* Section 2: Parameter Dispenser Pakan (Servo & Cooldown) */}
        <div className="card settings-card">
          <div className="card-header">
            <div>
              <h2 className="card-title">
                <ShieldCheck size={18} className="text-cyan" />
                Parameter Dispenser Pakan (Servo)
              </h2>
              <p className="card-subtitle">
                Atur jeda keselamatan pencegah overfeeding dan durasi putaran katup servo
              </p>
            </div>
          </div>

          <div className="settings-grid-cols">
            <div className="form-group">
              <label className="form-label" htmlFor="set_min_gap_min">
                Jeda Minimal Pakan (Safety Cooldown):
              </label>
              <div className="input-with-suffix">
                <input
                  id="set_min_gap_min"
                  type="number"
                  min="5"
                  max="360"
                  className="form-input"
                  value={formData.min_gap_min}
                  onChange={(e) => handleChange('min_gap_min', e.target.value)}
                  required
                />
                <span className="input-suffix">Menit</span>
              </div>
              <span className="form-help-text">Standar keamanan kolam: 30 menit antar sesi pakan</span>
            </div>

            <div className="form-group">
              <label className="form-label" htmlFor="set_default_duration_ms">
                Durasi Buka Servo Default:
              </label>
              <div className="input-with-suffix">
                <input
                  id="set_default_duration_ms"
                  type="number"
                  min="200"
                  max="5000"
                  step="50"
                  className="form-input"
                  value={formData.default_duration_ms}
                  onChange={(e) => handleChange('default_duration_ms', e.target.value)}
                  required
                />
                <span className="input-suffix">ms</span>
              </div>
              <span className="form-help-text">Default saat ini 750 ms (dapat disesuaikan 200–5000 ms)</span>
            </div>
          </div>
        </div>

        {/* Section 3: Notifikasi Browser & Alarm Suara */}
        <div className="card settings-card">
          <div className="card-header">
            <div>
              <h2 className="card-title">
                <Bell size={18} className="text-cyan" />
                Notifikasi Sistem &amp; Alarm Suara
              </h2>
              <p className="card-subtitle">
                Peringatan otomatis di layar perangkat &amp; nada suara pelan saat suhu di luar batas aman atau air surut
              </p>
            </div>
          </div>

          <div className="theme-toggle-row">
            <div className="theme-toggle-info">
              <span className="theme-current-label">
                Notifikasi Popup Browser:{' '}
                <strong>
                  {notifPermission === 'unsupported'
                    ? 'Tidak Didukung Browser'
                    : notifPermission === 'denied'
                    ? 'Izin Diblokir'
                    : alertPrefs?.browserNotif
                    ? 'Aktif'
                    : 'Nonaktif'}
                </strong>
              </span>
              <p className="theme-current-desc">
                Munculkan popup peringatan pada desktop/HP selama tab SiPIO terbuka saat kondisi akuarium tidak aman.
              </p>
            </div>

            <label
              className="switch"
              title={alertPrefs?.browserNotif ? 'Matikan Popup Notifikasi' : 'Aktifkan Popup Notifikasi'}
              style={notifPermission === 'unsupported' ? { opacity: 0.5, cursor: 'not-allowed' } : undefined}
            >
              <input
                type="checkbox"
                aria-label="Notifikasi Popup Browser"
                checked={Boolean(alertPrefs?.browserNotif)}
                disabled={notifPermission === 'unsupported'}
                onChange={onToggleBrowserNotif}
              />
              <span className="slider" />
            </label>
          </div>

          <div className="theme-toggle-row" style={{ marginTop: '12px' }}>
            <div className="theme-toggle-info">
              <span className="theme-current-label">
                Alarm Suara Peringatan: <strong>{alertPrefs?.soundAlert ? 'Aktif (Bunyi Pelan)' : 'Senyap'}</strong>
              </span>
              <p className="theme-current-desc">
                Putar nada pengingat singkat saat level air rendah atau suhu air terlalu dingin/panas.
              </p>
            </div>

            <label
              className="switch"
              title={alertPrefs?.soundAlert ? 'Matikan Alarm Suara' : 'Aktifkan Alarm Suara'}
            >
              <input
                type="checkbox"
                aria-label="Alarm Suara Peringatan"
                checked={Boolean(alertPrefs?.soundAlert)}
                onChange={onToggleSoundAlert}
              />
              <span className="slider" />
            </label>
          </div>

          <div style={{ marginTop: '14px', display: 'flex', justifyContent: 'flex-end' }}>
            <button
              type="button"
              className="camera-btn"
              onClick={onTestAlertNotification}
            >
              <Volume2 size={15} />
              <span>Uji Notifikasi &amp; Bunyi Alarm</span>
            </button>
          </div>
        </div>

        {/* Section 4: Preferensi Tema & Tampilan */}
        <div className="card settings-card">
          <div className="card-header">
            <div>
              <h2 className="card-title">
                <Sun size={18} className="text-cyan" />
                Preferensi Tampilan & Pengguna
              </h2>
              <p className="card-subtitle">
                Sesuaikan tema kontras tinggi untuk pengamatan di bawah sinar matahari luar ruangan
              </p>
            </div>
          </div>

          <div className="theme-toggle-row">
            <div className="theme-toggle-info">
              <span className="theme-current-label">
                Mode Aktif: <strong>{theme === 'dark' ? 'Mode Malam (Gelap)' : 'Mode Siang Kolam (Terang)'}</strong>
              </span>
              <p className="theme-current-desc">
                {theme === 'dark'
                  ? 'Hemat baterai pada layar AMOLED & nyaman di malam hari'
                  : 'Tampilan terang alami dengan kontras jelas untuk siang hari'}
              </p>
            </div>

            <label
              className="switch"
              title={theme === 'dark' ? 'Ganti ke Mode Siang' : 'Ganti ke Mode Malam'}
            >
              <input
                type="checkbox"
                aria-label="Mode Malam"
                checked={theme === 'dark'}
                onChange={() => {
                  if (triggerHaptic) triggerHaptic(30)
                  toggleTheme()
                }}
              />
              <span className="slider" />
            </label>
          </div>

          <div className="theme-toggle-row" style={{ marginTop: '12px' }}>
            <div className="theme-toggle-info">
              <span className="theme-current-label">
                Tingkat Kontras: <strong>{contrast === 'high' ? 'Kontras Tinggi (Outdoor Sunlight)' : 'Kontras Standar'}</strong>
              </span>
              <p className="theme-current-desc">
                {contrast === 'high'
                  ? 'Batas kartu dipertebal dan teks dipertegas untuk keterbacaan optimal di bawah terik matahari luar ruangan'
                  : 'Rasio kontras standar yang seimbang untuk penggunaan harian'}
              </p>
            </div>

            <label
              className="switch"
              title={contrast === 'high' ? 'Kembalikan Kontras Standar' : 'Aktifkan Kontras Tinggi'}
            >
              <input
                type="checkbox"
                aria-label="Kontras Tinggi"
                checked={contrast === 'high'}
                onChange={() => {
                  if (triggerHaptic) triggerHaptic(30)
                  if (toggleContrast) toggleContrast()
                }}
              />
              <span className="slider" />
            </label>
          </div>
        </div>

        {/* Section 5: Konektivitas Hardware & IoT */}
        <div className="card settings-card">
          <div className="card-header">
            <div>
              <h2 className="card-title">
                <Wifi size={18} className="text-cyan" />
                Integrasi Jaringan &amp; Perangkat Akuarium
              </h2>
              <p className="card-subtitle">Status kanal komunikasi perangkat dispenser, kamera, dan server backend</p>
            </div>
          </div>

          <div className="settings-hw-list">
            <div className="hw-row">
              <div className="hw-info">
                <strong>FastAPI WebSocket &amp; MQTT Bridge</strong>
                <span>{WS_URL}</span>
              </div>
              <span className={`status-tag ${backendConnection?.isConnected ? 'success' : 'warning'}`}>
                {backendConnection?.isConnected
                  ? (backendConnection?.mqttConnected ? 'Live (MQTT Aktif)' : 'Terhubung Live')
                  : 'Mode Simulasi Browser'}
              </span>
            </div>

            <div className="hw-row">
              <div className="hw-info">
                <strong>Modul Dispenser Pakan</strong>
                <span>Sinyal Wi-Fi: {espStatus.online ? `${espStatus.rssi} dBm` : 'Offline'}</span>
              </div>
              <span className={`status-tag ${espStatus.online ? 'success' : 'danger'}`}>
                {espStatus.online ? 'Online' : 'Offline'}
              </span>
            </div>

            <div className="hw-row">
              <div className="hw-info">
                <strong>Kamera Pemantau Akuarium</strong>
                <span>Alamat Snapshot: /camera/pond_latest.jpg</span>
              </div>
              <span className={`status-tag ${camStatus.online ? 'success' : 'danger'}`}>
                {camStatus.online ? 'Aktif' : 'Mati'}
              </span>
            </div>
          </div>
        </div>

        {/* Section 6: Pemeliharaan Data & Kalibrasi */}
        <div className="card settings-card">
          <div className="card-header">
            <div>
              <h2 className="card-title">
                <Database size={18} className="text-cyan" />
                Pemeliharaan & Manajemen Data
              </h2>
              <p className="card-subtitle">Alat reset jeda keamanan dan data simulasi</p>
            </div>
          </div>

          <div className="maintenance-actions-row">
            <button
              type="button"
              className="btn-outline-warning"
              onClick={() => {
                if (window.confirm('Reset status cooldown pakan sekarang? (Tombol beri pakan akan langsung siap digunakan)')) {
                  onResetCooldown()
                }
              }}
            >
              <RotateCcw size={16} />
              <span>Reset Cooldown Pakan Sekarang</span>
            </button>

            <button
              type="button"
              className="btn-outline-danger"
              onClick={() => {
                if (window.confirm('PERINGATAN: Kembalikan semua data ke kondisi simulasi awal pabrik? Log dan jadwal yang tersimpan di localStorage akan di-reset.')) {
                  onResetData()
                }
              }}
            >
              <RotateCcw size={16} />
              <span>Reset Semua Data ke Default</span>
            </button>
          </div>

          {authUser && onLogout && (
            <div className="theme-toggle-row" style={{ marginTop: '14px' }}>
              <div className="theme-toggle-info">
                <span className="theme-current-label" style={{ display: 'flex', alignItems: 'center', gap: '6px' }}>
                  <User size={15} className="text-cyan" />
                  Akun Aktif: <strong>{authUser.name}</strong>
                </span>
                <p className="theme-current-desc">{authUser.email}</p>
              </div>
              <button
                type="button"
                className="btn-outline-danger"
                onClick={onLogout}
              >
                <LogOut size={15} />
                <span>Keluar</span>
              </button>
            </div>
          )}
        </div>

        {/* Submit Bar */}
        <div className="settings-submit-bar">
          <button type="submit" className="save-settings-btn">
            <Save size={18} />
            <span>Simpan Semua Pengaturan</span>
          </button>
        </div>
      </form>
    </div>
  )
}
