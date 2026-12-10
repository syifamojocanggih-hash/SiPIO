import React from 'react'
import { Camera } from 'lucide-react'
import { CameraMonitor } from '../components/CameraMonitor'
import { WaterClarityAnalyzer } from '../components/WaterClarityAnalyzer'

export function CameraPage({
  camStatus,
  cameraUpdate,
  cameraServoStatus,
  hopperStock,
  onRefillHopper,
  snapshotHistory,
  onCaptureSnapshot,
  onAddCareNote,
  onNavigate,
  triggerHaptic
}) {
  const handleNavigateToWaterChange = () => {
    if (onNavigate) {
      onNavigate('feeder')
      setTimeout(() => {
        const el = document.getElementById('sec-aquarium-care')
        if (el) {
          el.scrollIntoView({ behavior: 'smooth', block: 'start' })
        }
      }, 120)
    }
  }

  return (
    <div className="page-view animate-fade-in" id="page-camera">
      {/* 1. Page Header */}
      <div className="page-header">
        <div className="page-header-text">
          <div className="page-title-row">
            <div className="page-icon-badge camera">
              <Camera size={20} />
            </div>
            <h1 className="page-title">Pemantauan Kamera Akuarium</h1>
          </div>
          <p className="page-subtitle">
            Pemantauan visual aktivitas ikan di akuarium, kondisi air, dan perbandingan sebelum serta sesudah pakan
          </p>
        </div>
      </div>

      {/* 2. Main Camera Monitor */}
      <div className="camera-main-panel">
        <CameraMonitor
          camStatus={camStatus}
          cameraUpdate={cameraUpdate}
          cameraServoStatus={cameraServoStatus}
          hopperStock={hopperStock}
          onRefillHopper={onRefillHopper}
          snapshotHistory={snapshotHistory}
          onCaptureSnapshot={onCaptureSnapshot}
          onOpenHistory={() => onNavigate && onNavigate('camera-history')}
          triggerHaptic={triggerHaptic}
        />
      </div>

      {/* 3. Analisis Kejernihan Air Kolam (Computer Vision Optik Tanpa AI Berat) */}
      <WaterClarityAnalyzer
        onAddCareNote={onAddCareNote}
        onNavigateToWaterChange={handleNavigateToWaterChange}
        triggerHaptic={triggerHaptic}
        cameraImageSrc={cameraUpdate?.url || '/camera/pond_latest.jpg'}
      />
    </div>
  )
}
