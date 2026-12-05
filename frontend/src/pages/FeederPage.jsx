import React, { useState, useEffect, useMemo } from 'react'
import { PlayCircle } from 'lucide-react'
import { FeedActionCard } from '../components/FeedActionCard'
import { ScheduleManager } from '../components/ScheduleManager'
import { FeedLogs } from '../components/FeedLogs'
import { VacationModeCard } from '../components/VacationModeCard'
import { AquariumCareCard } from '../components/AquariumCareCard'

export function FeederPage({
  telemetry,
  thresholds,
  lastFeed,
  lastFeedTimestamp,
  schedules,
  feedLogs,
  onTriggerFeed,
  onResetCooldown,
  onAddSchedule,
  onEditSchedule,
  onToggleSchedule,
  onDeleteSchedule,
  onUpdateSchedules,
  triggerHaptic,
  vacationMode,
  onUpdateVacationMode,
  hopperStock,
  onRefillHopper,
  onUpdateHopperCapacity,
  aquariumCare,
  onMarkWaterChange,
  onUpdateCareInterval,
  onAddCareNote,
  onDeleteCareNote
}) {
  const [now, setNow] = useState(() => new Date())

  // Update interval setiap 15 detik agar status 'Sudah' / 'Belum' reaktif tepat waktu
  useEffect(() => {
    const timer = setInterval(() => {
      setNow(new Date())
    }, 15000)
    return () => clearInterval(timer)
  }, [])

  // Hitung jadwal aktif untuk hari ini, progres terlaksana, dan jadwal berikutnya
  const scheduleTodayStats = useMemo(() => {
    if (!Array.isArray(schedules) || schedules.length === 0) {
      return { totalToday: 0, completedToday: 0, isAllDone: false, nextTime: null }
    }

    const currentMinutes = now.getHours() * 60 + now.getMinutes()
    const currentDayIdx = now.getDay()
    const dayNames = ['minggu', 'senin', 'selasa', 'rabu', 'kamis', 'jumat', 'sabtu']
    const currentDayName = dayNames[currentDayIdx]
    const isWeekend = currentDayIdx === 0 || currentDayIdx === 6

    const activeToday = schedules
      .filter((s) => {
        if (!s.enabled) return false
        const daysStr = (s.days || 'Setiap Hari').toLowerCase()
        if (daysStr.includes('setiap hari') || daysStr.includes('daily') || daysStr.includes('all')) return true
        if (daysStr.includes('akhir pekan') || daysStr.includes('weekend')) return isWeekend
        if (daysStr.includes('hari kerja') || daysStr.includes('weekday')) return !isWeekend
        return daysStr.includes(currentDayName)
      })
      .sort((a, b) => {
        const [ah, am] = String(a.time || '00:00').split(':').map(Number)
        const [bh, bm] = String(b.time || '00:00').split(':').map(Number)
        return ((ah || 0) * 60 + (am || 0)) - ((bh || 0) * 60 + (bm || 0))
      })

    const completedToday = activeToday.filter((s) => {
      const [h, m] = String(s.time || '00:00').split(':').map(Number)
      const schMinutes = (h || 0) * 60 + (m || 0)
      return currentMinutes >= schMinutes
    }).length

    const nextSchedule = activeToday.find((s) => {
      const [h, m] = String(s.time || '00:00').split(':').map(Number)
      const schMinutes = (h || 0) * 60 + (m || 0)
      return currentMinutes < schMinutes
    })

    const totalToday = activeToday.length
    const isAllDone = totalToday > 0 && completedToday >= totalToday

    return {
      totalToday,
      completedToday,
      isAllDone,
      nextTime: nextSchedule ? nextSchedule.time : null
    }
  }, [schedules, now])

  return (
    <div className="page-view animate-fade-in" id="page-feeder">
      {/* 1. Page Header */}
      <div className="page-header">
        <div className="page-header-text">
          <div className="page-title-row">
            <div className="page-icon-badge feeder">
              <PlayCircle size={20} />
            </div>
            <h1 className="page-title">Pakan & Jadwal Otomatis</h1>
          </div>
          <p className="page-subtitle">
            Kontrol servo dispenser pakan secara instan, atur jadwal feeding harian otomatis, dan tinjau riwayat audit log
          </p>
        </div>
      </div>

      {/* 2. Top Hero: Unified Feeder Card (3/5 Kontrol Manual + 2/5 Status Feeder & Kolam) */}
      <div className="feeder-hero-section">
        <FeedActionCard
          telemetry={telemetry}
          thresholds={thresholds}
          lastFeed={lastFeed}
          lastFeedTimestamp={lastFeedTimestamp}
          onTriggerFeed={onTriggerFeed}
          onResetCooldown={onResetCooldown}
          triggerHaptic={triggerHaptic}
          scheduleTodayStats={scheduleTodayStats}
          vacationMode={vacationMode}
        />
      </div>

      {/* 3. Mode Liburan Akuarium (Vacation Safe Mode) */}
      <div className="feeder-vacation-section">
        <VacationModeCard
          vacationMode={vacationMode}
          onUpdateVacationMode={onUpdateVacationMode}
          schedules={schedules}
          telemetry={telemetry}
          triggerHaptic={triggerHaptic}
          liveHopperGrams={hopperStock?.currentGrams}
        />
      </div>

      {/* 4. Pelacak Stok Pelet & Pengingat Ganti Air / Catatan Perawatan */}
      <AquariumCareCard
        hopperStock={hopperStock}
        onRefillHopper={onRefillHopper}
        onUpdateHopperCapacity={onUpdateHopperCapacity}
        aquariumCare={aquariumCare}
        onMarkWaterChange={onMarkWaterChange}
        onUpdateCareInterval={onUpdateCareInterval}
        onAddCareNote={onAddCareNote}
        onDeleteCareNote={onDeleteCareNote}
        schedules={schedules}
        vacationMode={vacationMode}
        triggerHaptic={triggerHaptic}
      />

      {/* 5. Two Stacked Sections: Schedule Manager & Feeding Logs */}
      <div className="feeder-content-grid">
        <div className="feeder-schedule-col">
          <ScheduleManager
            schedules={schedules}
            onAddSchedule={onAddSchedule}
            onEditSchedule={onEditSchedule}
            onToggleSchedule={onToggleSchedule}
            onDeleteSchedule={onDeleteSchedule}
            onUpdateSchedules={onUpdateSchedules}
            triggerHaptic={triggerHaptic}
            now={now}
            vacationMode={vacationMode}
          />
        </div>

        <div className="feeder-logs-col">
          <FeedLogs logs={feedLogs} />
        </div>
      </div>
    </div>
  )
}
