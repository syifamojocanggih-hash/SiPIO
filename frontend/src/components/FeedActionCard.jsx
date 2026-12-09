import React, { useState, useMemo } from 'react'
import { Play, Check, Info, Clock, AlertCircle, Calendar, Droplets, Palmtree, ShieldCheck, Package } from 'lucide-react'
import { formatShortDateTime } from '../utils/formatters'

export function FeedActionCard({ 
  telemetry, 
  thresholds, 
  lastFeed, 
  lastFeedTimestamp,
  onTriggerFeed, 
  triggerHaptic,
  scheduleTodayStats,
  vacationMode
}) {
  const [duration, setDuration] = useState(thresholds.default_duration_ms || 750)
  const [feedingState, setFeedingState] = useState('idle') // idle | sending | active | completed
  const [remainingTime, setRemainingTime] = useState(0)

  // Safety checks
  const isWaterLow = !telemetry.level_ok
  const isTempOutOfRange = telemetry.temp > 0 && (telemetry.temp < thresholds.temp_min || telemetry.temp > thresholds.temp_max)
  const hasIrFeedSensor = telemetry.feed_ok !== null && telemetry.feed_ok !== undefined
  const isFeedEmptyIr = telemetry.feed_ok === false

  // Timestamp pakan terakhir (prioritaskan sumber tunggal lastFeed agar sinkron dengan Overview)
  const effectiveLastFeedTime = (lastFeed && lastFeed.timestamp ? lastFeed.timestamp : 0) || lastFeedTimestamp || 0

  // Label pakan terakhir (sinkron dengan OverviewPage)
  const lastFeedDisplay = useMemo(() => {
    if (lastFeed && lastFeed.time) {
      return lastFeed.relative ? `${lastFeed.time} · ${lastFeed.relative}` : lastFeed.time
    }
    if (!effectiveLastFeedTime || effectiveLastFeedTime <= 0) return 'Belum ada'
    return formatShortDateTime(effectiveLastFeedTime)
  }, [lastFeed, effectiveLastFeedTime])

  const handleFeedClick = async () => {
    if (isWaterLow) {
      alert('Tindakan Dibatalkan: Level air kolam terdeteksi rendah. Untuk keselamatan ikan dan peralatan, pakan ditunda.')
      return
    }

    if (isTempOutOfRange) {
      const confirmTemp = window.confirm(
        `Perhatian: Suhu air saat ini ${telemetry.temp.toFixed(1)}°C di luar batas ideal (${thresholds.temp_min}-${thresholds.temp_max}°C). Tetap berikan pakan?`
      )
      if (!confirmTemp) return
    }

    // Kirim perintah pakan terlebih dahulu & validasi respons backend sebelum menampilkan animasi aktif
    setFeedingState('sending')
    triggerHaptic(60)

    const result = await onTriggerFeed({
      source: 'Manual (Dashboard)',
      duration_ms: duration,
      result: 'done',
      reason: 'Diberikan manual via tombol feeder'
    })

    if (result && result.success === false) {
      setFeedingState('idle')
      alert(result.error || 'Pemberian pakan ditolak oleh server.')
      return
    }

    // Perintah diterima: tampilkan durasi putaran servo secara visual
    setFeedingState('active')
    const totalSeconds = duration / 1000
    setRemainingTime(totalSeconds)

    const interval = setInterval(() => {
      setRemainingTime((prev) => {
        if (prev <= 0.2) {
          clearInterval(interval)
          setFeedingState('completed')
          triggerHaptic(100)

          setTimeout(() => {
            setFeedingState('idle')
          }, 1000)
          return 0
        }
        return +(prev - 0.2).toFixed(1)
      })
    }, 200)
  }

  return (
    <article id="sec-feeder" className="card feeder-combined-hero-card">
      <div className="feeder-hero-grid">
        {/* Kolom Kiri: 3/5 Skala Ukuran - Kontrol Pakan Manual */}
        <div className="feeder-hero-action-col">
          <div className="card-header feeder-hero-header">
            <div>
              <h2 className="card-title">
                <Play size={18} className="text-cyan" />
                Kontrol Manual Feeder
              </h2>
              <p className="card-subtitle">Picukan putaran servo untuk memberi pelet langsung</p>
            </div>
          </div>

          <div className="feed-action-box">
            {/* Duration selector */}
            <div>
              <label className="form-label" style={{ marginBottom: '8px', display: 'block' }}>
                Durasi Buka Servo Feeder:
              </label>
              <div className="duration-selector" role="radiogroup" aria-label="Pilih durasi putaran servo">
                {[500, 750, 1000].map((dur) => (
                  <button
                    key={dur}
                    type="button"
                    className={`duration-btn ${duration === dur ? 'active' : ''}`}
                    onClick={() => setDuration(dur)}
                    disabled={feedingState !== 'idle'}
                  >
                    <span className="duration-btn-ms">{dur} ms</span>
                    <span className="duration-btn-g">~{(dur / 400).toFixed(1).replace(/\.0$/, '')}g</span>
                  </button>
                ))}
              </div>
            </div>

            {/* Primary CTA Button (Beri Pakan Manual selalu aktif saat air aman) */}
            <button
              type="button"
              id="btn-feed-now"
              className={`btn-feed-now ${feedingState === 'active' ? 'active-feeding' : ''}`}
              onClick={handleFeedClick}
              disabled={feedingState !== 'idle' || isWaterLow}
              aria-label="Tombol Beri Pakan Sekarang"
            >
              {feedingState === 'idle' && (
                <>
                  {isWaterLow ? (
                    <>
                      <AlertCircle size={18} />
                      <span className="btn-feed-text">Level Air Rendah: Feeder Terkunci</span>
                    </>
                  ) : (
                    <>
                      <Play size={18} fill="currentColor" />
                      <span className="btn-feed-text">Beri Pakan Sekarang</span>
                      <span className="btn-feed-chip">{duration}ms</span>
                    </>
                  )}
                </>
              )}

              {feedingState === 'sending' && (
                <span>Mengirim perintah ke dispenser...</span>
              )}

              {feedingState === 'active' && (
                <span>Servo Aktif: {remainingTime}s tersisa</span>
              )}

              {feedingState === 'completed' && (
                <>
                  <Check size={20} />
                  <span>Pemberian Pakan Selesai!</span>
                </>
              )}
            </button>

            {/* Info status keselamatan sensor */}
            <div className="feed-rules-notice">
              <Info size={16} className="text-cyan" style={{ flexShrink: 0, marginTop: '2px' }} />
              <span>
                {isWaterLow
                  ? 'Tombol dinonaktifkan secara otomatis karena sensor float switch mendeteksi level air rendah.'
                  : 'Kontrol manual aktif. Sensor float switch memantau level air kolam secara otomatis.'}
              </span>
            </div>
          </div>
        </div>

        {/* Kolom Kanan: 2/5 Skala Ukuran - Status Feeder & Parameter Keselamatan */}
        <div className="feeder-hero-stats-col">
          <div className="card-header feeder-hero-header">
            <div>
              <h3 className="card-title feeder-stats-heading">
                <ShieldCheck size={18} className="text-emerald" />
                Status & Kesiapan Feeder
              </h3>
              <p className="card-subtitle">Kondisi operasional, jadwal & proteksi sensor</p>
            </div>
          </div>

          <div className="feeder-hero-stats-grid">
            {/* 1. Jadwal Hari Ini */}
            <div className="feeder-hero-stat-card">
              <div className="feeder-stat-card-top">
                <span className="stat-chip-label">Jadwal Hari Ini</span>
                <Calendar size={15} className="text-dim" />
              </div>
              <div className={`stat-chip-val ${scheduleTodayStats?.totalToday === 0 ? 'text-dim' : scheduleTodayStats?.isAllDone ? 'text-emerald' : 'text-cyan'}`}>
                {scheduleTodayStats?.totalToday === 0
                  ? 'Tidak Ada'
                  : scheduleTodayStats?.isAllDone
                  ? `Selesai (${scheduleTodayStats.completedToday}/${scheduleTodayStats.totalToday})`
                  : `${scheduleTodayStats?.completedToday ?? 0}/${scheduleTodayStats?.totalToday ?? 0} · Jam ${scheduleTodayStats?.nextTime || '--:--'}`}
              </div>
              <div className="feeder-stat-bar-track">
                <div 
                  className="feeder-stat-bar-fill" 
                  style={{ 
                    width: scheduleTodayStats?.totalToday > 0 
                      ? `${Math.round((scheduleTodayStats.completedToday / scheduleTodayStats.totalToday) * 100)}%` 
                      : '0%' 
                  }} 
                />
              </div>
            </div>

            {/* 2. Level Air & Interlock */}
            <div className="feeder-hero-stat-card">
              <div className="feeder-stat-card-top">
                <span className="stat-chip-label">Level Air Kolam</span>
                <Droplets size={15} className={isWaterLow ? 'text-rose' : 'text-emerald'} />
              </div>
              <div className={`stat-chip-val ${isWaterLow ? 'text-rose' : 'text-emerald'}`}>
                {isWaterLow ? 'Rendah (Hold)' : 'Normal (Aman)'}
              </div>
              <div className="feeder-stat-bar-track">
                <div 
                  className={`feeder-stat-bar-fill ${isWaterLow ? 'danger' : 'success'}`} 
                  style={{ width: isWaterLow ? '30%' : '100%' }} 
                />
              </div>
            </div>

            {/* 3. Pakan Terakhir */}
            <div className="feeder-hero-stat-card">
              <div className="feeder-stat-card-top">
                <span className="stat-chip-label">Pakan Terakhir</span>
                <Clock size={15} className="text-dim" />
              </div>
              <div className="stat-chip-val text-main">
                {lastFeedDisplay}
              </div>
              <div className="feeder-stat-bar-track">
                <div 
                  className="feeder-stat-bar-fill cyan" 
                  style={{ width: '100%' }} 
                />
              </div>
            </div>

            {/* 4. Mode Liburan */}
            <div className="feeder-hero-stat-card">
              <div className="feeder-stat-card-top">
                <span className="stat-chip-label">Mode Liburan</span>
                <Palmtree size={15} className={vacationMode?.enabled ? 'text-emerald' : 'text-dim'} />
              </div>
              <div className={`stat-chip-val ${vacationMode?.enabled ? 'text-emerald' : 'text-dim'}`}>
                {vacationMode?.enabled ? `Aktif · ${vacationMode.days} Hari` : 'Nonaktif'}
              </div>
              <div className="feeder-stat-bar-track">
                <div 
                  className={`feeder-stat-bar-fill ${vacationMode?.enabled ? 'emerald' : 'neutral'}`} 
                  style={{ width: vacationMode?.enabled ? '100%' : '0%' }} 
                />
              </div>
            </div>

            {/* 5. Status Stok Pakan Sensor IR (Batas 65 mm) */}
            <div className="feeder-hero-stat-card" style={{ gridColumn: '1 / -1' }}>
              <div className="feeder-stat-card-top">
                <span className="stat-chip-label">Stok Pakan (Sensor IR 65 mm · D6)</span>
                <Package size={15} className={!hasIrFeedSensor ? 'text-dim' : isFeedEmptyIr ? 'text-rose' : 'text-emerald'} />
              </div>
              <div className={`stat-chip-val ${!hasIrFeedSensor ? 'text-dim' : isFeedEmptyIr ? 'text-rose' : 'text-emerald'}`}>
                {!hasIrFeedSensor
                  ? 'Menunggu Pembacaan Sensor IR'
                  : isFeedEmptyIr
                    ? 'Pakan Habis (Kosong > 65 mm)'
                    : 'Pakan Tersedia (Terdeteksi <= 65 mm)'}
              </div>
              <div className="feeder-stat-bar-track">
                <div
                  className={`feeder-stat-bar-fill ${!hasIrFeedSensor ? 'neutral' : isFeedEmptyIr ? 'danger' : 'success'}`}
                  style={{ width: !hasIrFeedSensor ? '0%' : isFeedEmptyIr ? '15%' : '100%' }}
                />
              </div>
            </div>
          </div>
        </div>
      </div>
    </article>
  )
}
