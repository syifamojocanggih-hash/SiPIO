import React, { useState, useEffect } from 'react'
import {
  ArrowLeft,
  History,
  Clock,
  Eye,
  Sparkles,
  Download,
  Trash2,
  Maximize2,
  X,
  CameraOff
} from 'lucide-react'
import { formatShortDateTime } from '../utils/formatters'

export function CameraHistoryPage({
  snapshotHistory = [],
  onClearSnapshotHistory,
  onDeleteSnapshot,
  onBack,
  triggerHaptic
}) {
  const [filterArea, setFilterArea] = useState('all') // 'all' | 'kolam' | 'hopper'
  const [detailSnap, setDetailSnap] = useState(null)

  useEffect(() => {
    if (!detailSnap) return
    const handleKeyDown = (e) => {
      if (e.key === 'Escape') setDetailSnap(null)
    }
    window.addEventListener('keydown', handleKeyDown)
    return () => window.removeEventListener('keydown', handleKeyDown)
  }, [detailSnap])

  const sortedAll = [...snapshotHistory]
    .filter((item) => item && item.src)
    .sort((a, b) => (b.timestamp || 0) - (a.timestamp || 0))

  const visibleList = filterArea === 'all'
    ? sortedAll
    : sortedAll.filter((snap) => (snap.area || 'kolam') === filterArea)

  const kolamCount = sortedAll.filter((s) => (s.area || 'kolam') === 'kolam').length
  const hopperCount = sortedAll.filter((s) => s.area === 'hopper').length

  const handleDownload = (snap) => {
    if (!snap?.src) return
    if (triggerHaptic) triggerHaptic(25)
    const link = document.createElement('a')
    link.href = snap.src
    link.download = `sipio_${snap.area || 'kolam'}_${snap.timestamp || Date.now()}.jpg`
    document.body.appendChild(link)
    link.click()
    document.body.removeChild(link)
  }

  return (
    <div className="page-view animate-fade-in" id="page-camera-history">
      {/* Header & Tombol Kembali */}
      <div className="page-header" style={{ flexWrap: 'wrap', gap: '12px' }}>
        <div className="page-header-text">
          <div style={{ display: 'flex', alignItems: 'center', gap: '10px', flexWrap: 'wrap', marginBottom: '6px' }}>
            <button
              type="button"
              className="camera-btn"
              onClick={() => {
                if (triggerHaptic) triggerHaptic(20)
                if (onBack) onBack()
              }}
            >
              <ArrowLeft size={15} />
              <span>Kembali ke Kamera</span>
            </button>
          </div>
          <div className="page-title-row">
            <div className="page-icon-badge camera">
              <History size={20} />
            </div>
            <h1 className="page-title">Riwayat Tangkapan Kamera</h1>
          </div>
          <p className="page-subtitle">
            Galeri perbandingan foto permukaan akuarium dan wadah pakan hopper
          </p>
        </div>

        {visibleList.length > 0 && onClearSnapshotHistory && (
          <button
            type="button"
            className="btn-outline-danger"
            onClick={() => {
              if (triggerHaptic) triggerHaptic(35)
              setDetailSnap(null)
              onClearSnapshotHistory(filterArea === 'all' ? undefined : filterArea)
            }}
          >
            <Trash2 size={15} />
            <span>
              {filterArea === 'all'
                ? 'Bersihkan Semua'
                : filterArea === 'kolam'
                  ? 'Bersihkan Akuarium'
                  : 'Bersihkan Hopper'}
            </span>
          </button>
        )}
      </div>

      {/* Filter Tab Area */}
      <div className="camera-nav-tabs" role="tablist" aria-label="Filter area riwayat foto">
        <button
          type="button"
          role="tab"
          aria-selected={filterArea === 'all'}
          className={`tab-btn ${filterArea === 'all' ? 'active' : ''}`}
          onClick={() => setFilterArea('all')}
        >
          <span>Semua ({sortedAll.length})</span>
        </button>

        <button
          type="button"
          role="tab"
          aria-selected={filterArea === 'kolam'}
          className={`tab-btn ${filterArea === 'kolam' ? 'active' : ''}`}
          onClick={() => setFilterArea('kolam')}
        >
          <Eye size={15} />
          <span>Akuarium ({kolamCount})</span>
        </button>

        <button
          type="button"
          role="tab"
          aria-selected={filterArea === 'hopper'}
          className={`tab-btn ${filterArea === 'hopper' ? 'active' : ''}`}
          onClick={() => setFilterArea('hopper')}
        >
          <Sparkles size={15} />
          <span>Hopper ({hopperCount})</span>
        </button>
      </div>

      {/* Grid Galeri Luas */}
      {visibleList.length === 0 ? (
        <div className="card cam-history-empty-card">
          <CameraOff size={32} className="text-dim" />
          <p style={{ margin: '8px 0 0', fontSize: '0.88rem', color: 'var(--text-dim)' }}>
            Belum ada riwayat tangkapan foto untuk kategori ini.
          </p>
        </div>
      ) : (
        <div className="cam-history-page-grid">
          {visibleList.map((snap) => (
            <article key={snap.id} className="card cam-history-card">
              <button
                type="button"
                className="cam-history-media-btn"
                onClick={() => setDetailSnap(snap)}
                aria-label={`Perbesar foto ${snap.label}`}
              >
                <img src={snap.src} alt={snap.label} className="cam-history-card-img" />
              </button>

              <div className="cam-history-card-body">
                <div className="cam-history-card-meta">
                  <strong>{snap.label}</strong>
                  <span className="cam-time-pill">
                    {snap.area === 'hopper' ? 'Hopper' : 'Akuarium'}
                  </span>
                </div>

                <div className="cam-history-card-time">
                  <Clock size={13} className="text-dim" />
                  <span>{formatShortDateTime(snap.timestamp)}</span>
                </div>

                <div className="cam-history-card-actions">
                  <button
                    type="button"
                    className="cam-history-btn"
                    onClick={() => setDetailSnap(snap)}
                  >
                    <Maximize2 size={13} />
                    <span>Detail</span>
                  </button>

                  <button
                    type="button"
                    className="cam-history-btn"
                    onClick={() => handleDownload(snap)}
                  >
                    <Download size={13} />
                    <span>Unduh</span>
                  </button>

                  {onDeleteSnapshot && (
                    <button
                      type="button"
                      className="cam-history-btn"
                      onClick={() => {
                        if (detailSnap?.id === snap.id) setDetailSnap(null)
                        onDeleteSnapshot(snap.id)
                      }}
                      title="Hapus foto ini"
                      aria-label="Hapus foto ini"
                    >
                      <Trash2 size={13} />
                    </button>
                  )}
                </div>
              </div>
            </article>
          ))}
        </div>
      )}

      {/* Modal Detail Luas */}
      {detailSnap && (
        <div className="modal-backdrop" onClick={() => setDetailSnap(null)} role="dialog" aria-modal="true" aria-label="Detail tangkapan kamera">
          <div className="modal-box cam-detail-modal" onClick={(e) => e.stopPropagation()}>
            <div className="modal-header">
              <div style={{ display: 'flex', alignItems: 'center', gap: '8px', flexWrap: 'wrap' }}>
                <h3 style={{ fontSize: '1rem', fontWeight: '700', margin: 0 }}>
                  {detailSnap.area === 'hopper' ? 'Wadah Pakan (Hopper)' : 'Area Permukaan Akuarium'}
                </h3>
                <span className="cam-time-pill">
                  <Clock size={12} />
                  <span>{formatShortDateTime(detailSnap.timestamp)}</span>
                </span>
                <span className="cam-time-pill">{detailSnap.label}</span>
              </div>
              <button
                type="button"
                className="icon-btn"
                onClick={() => setDetailSnap(null)}
                aria-label="Tutup detail foto"
              >
                <X size={18} />
              </button>
            </div>
            <div className="cam-detail-body">
              <img src={detailSnap.src} alt={detailSnap.label} className="cam-detail-img" />
            </div>
          </div>
        </div>
      )}
    </div>
  )
}
