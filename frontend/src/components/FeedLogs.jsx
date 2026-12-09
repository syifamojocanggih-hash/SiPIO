import React, { useState, useEffect } from 'react'
import { FileText, Download, CheckCircle2, AlertTriangle, XCircle, History, X } from 'lucide-react'

const MAX_PREVIEW_LOGS = 6

export function FeedLogs({ logs }) {
  const [filterResult, setFilterResult] = useState('all')
  const [showAllModal, setShowAllModal] = useState(false)

  useEffect(() => {
    if (!showAllModal) return
    const handleKeyDown = (e) => {
      if (e.key === 'Escape') setShowAllModal(false)
    }
    window.addEventListener('keydown', handleKeyDown)
    return () => window.removeEventListener('keydown', handleKeyDown)
  }, [showAllModal])

  const filteredLogs = logs.filter((log) => {
    if (filterResult === 'all') return true
    return log.result === filterResult
  })

  const previewLogs = filteredLogs.slice(0, MAX_PREVIEW_LOGS)
  const hasMoreLogs = filteredLogs.length > MAX_PREVIEW_LOGS

  // Export CSV handler (D-09)
  const handleExportCSV = () => {
    if (logs.length === 0) {
      alert('Tidak ada log pakan untuk diekspor.')
      return
    }

    const headers = ['ID', 'Waktu', 'Pemicu', 'Durasi_ms', 'Hasil', 'Alasan']
    const rows = logs.map((log) => [
      log.id,
      `"${log.timestamp}"`,
      `"${log.source}"`,
      log.duration_ms,
      `"${log.result}"`,
      `"${log.reason || '-'}"`
    ])

    const csvContent = 'data:text/csv;charset=utf-8,' + [headers.join(','), ...rows.map((r) => r.join(','))].join('\n')
    const encodedUri = encodeURI(csvContent)
    const link = document.createElement('a')
    link.setAttribute('href', encodedUri)
    link.setAttribute('download', `sipio_feed_logs_${new Date().toISOString().slice(0, 10)}.csv`)
    document.body.appendChild(link)
    link.click()
    document.body.removeChild(link)
  }

  const getStatusBadge = (result) => {
    if (result === 'done') {
      return (
        <span className="status-tag success">
          <CheckCircle2 size={12} />
          <span>Selesai</span>
        </span>
      )
    }
    if (result === 'skipped') {
      return (
        <span className="status-tag warning">
          <AlertTriangle size={12} />
          <span>Ditunda</span>
        </span>
      )
    }
    return (
      <span className="status-tag danger">
        <XCircle size={12} />
        <span>Gagal</span>
      </span>
    )
  }

  const renderFilterSelect = (ariaLabel) => (
    <select
      className="form-input"
      style={{ minHeight: '38px', padding: '4px 10px', fontSize: '0.8rem' }}
      value={filterResult}
      onChange={(e) => setFilterResult(e.target.value)}
      aria-label={ariaLabel}
    >
      <option value="all">Semua Status</option>
      <option value="done">Hanya Selesai</option>
      <option value="skipped">Hanya Ditunda</option>
      <option value="failed">Hanya Gagal</option>
    </select>
  )

  const renderLogsTable = (rows, ariaLabel) => (
    <table className="logs-table" aria-label={ariaLabel}>
      <thead>
        <tr>
          <th scope="col">Waktu</th>
          <th scope="col">Pemicu</th>
          <th scope="col">Durasi</th>
          <th scope="col">Hasil</th>
          <th scope="col">Alasan / Catatan</th>
        </tr>
      </thead>
      <tbody>
        {rows.length === 0 ? (
          <tr>
            <td colSpan={5} style={{ textAlign: 'center', padding: '24px', color: 'var(--text-muted)' }}>
              Tidak ada catatan riwayat pemberian pakan sesuai filter.
            </td>
          </tr>
        ) : (
          rows.map((log) => (
            <tr key={log.id}>
              <td style={{ fontVariantNumeric: 'tabular-nums' }}>{log.timestamp}</td>
              <td>{log.source}</td>
              <td style={{ fontVariantNumeric: 'tabular-nums' }}>{log.duration_ms} ms</td>
              <td>{getStatusBadge(log.result)}</td>
              <td className="text-muted">{log.reason || '-'}</td>
            </tr>
          ))
        )}
      </tbody>
    </table>
  )

  return (
    <article className="card">
      <div className="card-header">
        <div>
          <h2 className="card-title">
            <FileText size={18} className="text-cyan" />
            Riwayat Pemberian Pakan
          </h2>
          <p className="card-subtitle">Log riwayat eksekusi jadwal pakan dan intervensi manual</p>
        </div>

        <div style={{ display: 'flex', alignItems: 'center', gap: '8px', flexWrap: 'wrap' }}>
          {renderFilterSelect('Filter status hasil pakan')}

          {/* Export CSV button (D-09) */}
          <button
            type="button"
            id="btn-export-csv"
            className="camera-btn"
            style={{ minHeight: '38px', padding: '6px 12px' }}
            onClick={handleExportCSV}
            aria-label="Unduh data log ke format CSV"
          >
            <Download size={14} />
            <span>Ekspor CSV</span>
          </button>
        </div>
      </div>

      <div className="table-responsive">
        {renderLogsTable(previewLogs, 'Tabel Riwayat Pemberian Pakan')}
      </div>

      {hasMoreLogs && (
        <div className="feed-logs-footer">
          <span className="feed-logs-count">
            Menampilkan {previewLogs.length} dari {filteredLogs.length} riwayat
          </span>
          <button
            type="button"
            className="feed-logs-all-btn"
            onClick={() => setShowAllModal(true)}
          >
            <History size={15} />
            <span>Cek Semua Riwayat ({filteredLogs.length})</span>
          </button>
        </div>
      )}

      {showAllModal && (
        <div
          className="modal-backdrop"
          onClick={() => setShowAllModal(false)}
          role="dialog"
          aria-modal="true"
          aria-labelledby="all-feed-logs-title"
        >
          <div className="modal-box feed-logs-modal" onClick={(e) => e.stopPropagation()}>
            <div className="modal-header">
              <div style={{ display: 'flex', alignItems: 'center', gap: '8px', flexWrap: 'wrap' }}>
                <History size={20} className="text-cyan" />
                <h3 id="all-feed-logs-title" style={{ fontSize: '1.05rem', fontWeight: '700', margin: 0 }}>
                  Semua Riwayat Pemberian Pakan ({filteredLogs.length})
                </h3>
              </div>

              <div style={{ display: 'flex', alignItems: 'center', gap: '8px', flexWrap: 'wrap' }}>
                {renderFilterSelect('Filter semua riwayat hasil pakan')}
                <button
                  type="button"
                  className="camera-btn"
                  style={{ minHeight: '38px', padding: '6px 12px' }}
                  onClick={handleExportCSV}
                  aria-label="Unduh seluruh log ke format CSV"
                >
                  <Download size={14} />
                  <span>Ekspor CSV</span>
                </button>
                <button
                  type="button"
                  className="icon-btn"
                  onClick={() => setShowAllModal(false)}
                  aria-label="Tutup modal semua riwayat"
                >
                  <X size={18} />
                </button>
              </div>
            </div>

            <div className="modal-body feed-logs-modal-body">
              <div className="table-responsive feed-logs-modal-scroll">
                {renderLogsTable(filteredLogs, 'Tabel Semua Riwayat Pemberian Pakan')}
              </div>
            </div>
          </div>
        </div>
      )}
    </article>
  )
}
