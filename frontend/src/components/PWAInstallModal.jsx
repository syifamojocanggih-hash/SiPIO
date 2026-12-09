import React, { useState, useEffect } from 'react'
import {
  Download,
  X,
  Share,
  PlusSquare,
  CheckCircle,
  WifiOff,
  Zap,
  Copy,
  Check,
  AlertCircle,
  Monitor,
  Smartphone,
  Lock,
  MoreVertical,
  Star
} from 'lucide-react'

export function PWAInstallModal({ pwaState, onClose }) {
  const {
    platform,
    browserInfo,
    hasNativePrompt,
    promptInstall,
    triggerHaptic,
    isInstalled
  } = pwaState

  const [feedback, setFeedback] = useState(null)
  const [copied, setCopied] = useState(false)
  const [isAttempting, setIsAttempting] = useState(false)

  const currentHost = typeof window !== 'undefined' ? window.location.host : 'localhost:5173'

  // Keyboard accessibility: Escape closes modal (R-32)
  useEffect(() => {
    const handleKeyDown = (e) => {
      if (e.key === 'Escape') {
        onClose()
      }
    }
    window.addEventListener('keydown', handleKeyDown)
    return () => window.removeEventListener('keydown', handleKeyDown)
  }, [onClose])

  const handleAction = async () => {
    triggerHaptic(50)
    setIsAttempting(true)
    const result = await promptInstall()
    setIsAttempting(false)

    if (result?.triggered) {
      if (result.outcome === 'accepted') {
        setFeedback({
          type: 'success',
          message: 'Pemasangan disetujui. SiPIO sedang ditambahkan ke perangkat Anda.'
        })
      } else {
        setFeedback({
          type: 'info',
          message: 'Pemasangan ditunda. Anda bisa memasang ulang kapan saja dari menu ini.'
        })
      }
    } else {
      setFeedback({
        type: 'warn',
        message:
          platform === 'desktop'
            ? 'Browser tidak membuka dialog otomatis. Gunakan ikon Pasang (⬇ / 🖥) di ujung kanan URL bar atau menu titik tiga (⋮) → Pasang SiPIO.'
            : 'Ketuk menu titik tiga (⋮) di pojok kanan atas Chrome lalu pilih "Pasang Aplikasi".'
      })
    }
  }

  const handleCopyLink = () => {
    triggerHaptic(30)
    try {
      navigator.clipboard.writeText(window.location.origin)
      setCopied(true)
      setTimeout(() => setCopied(false), 2500)
    } catch {
      // fallback
    }
  }

  const renderSteps = () => {
    if (isInstalled) {
      return (
        <div className="pwa-installed-banner">
          <CheckCircle size={20} className="text-emerald" />
          <div>
            <strong>Aplikasi SiPIO Sudah Terpasang</strong>
            <p>SiPIO siap dibuka kapan saja dalam mode standalone tanpa browser.</p>
          </div>
        </div>
      )
    }

    if (platform === 'ios') {
      const iosSteps = [
        {
          text: (
            <>
              Ketuk ikon <Share size={14} className="pwa-inline-icon" /> <strong>Bagikan (Share)</strong> di bilah bawah Safari.
            </>
          )
        },
        {
          text: (
            <>
              Pilih <PlusSquare size={14} className="pwa-inline-icon" /> <strong>Tambahkan ke Layar Utama</strong>.
            </>
          )
        },
        {
          text: (
            <>
              Ketuk <strong>Tambah (Add)</strong> di pojok kanan atas untuk menyelesaikan.
            </>
          )
        }
      ]
      return (
        <div className="pwa-guide-card">
          <div className="pwa-guide-head">
            <span>Cara Pasang di iPhone / iPad (Safari)</span>
          </div>
          <ol className="pwa-step-cards">
            {iosSteps.map((step, i) => (
              <li key={i}>
                <span className="pwa-step-num">{i + 1}</span>
                <span>{step.text}</span>
              </li>
            ))}
          </ol>
        </div>
      )
    }

    if (platform === 'desktop') {
      if (hasNativePrompt) {
        return (
          <div className="pwa-guide-card">
            <div className="pwa-guide-head">
              <span>Siap Dipasang Langsung ke Desktop</span>
            </div>
            <p className="pwa-guide-summary">
              Browser Anda mendukung pemasangan satu klik. Tekan <strong>Pasang Sekarang</strong> di bawah untuk membuat pintasan di Desktop dan Taskbar.
            </p>
          </div>
        )
      }

      const desktopSteps = [
        <>Klik ikon <strong>Pasang / Install</strong> di ujung kanan bilah alamat atas.</>,
        <>Atau buka menu <strong>Titik Tiga (⋮)</strong> → <strong>Pasang SiPIO...</strong></>,
        <>Konfirmasi <strong>Pasang (Install)</strong> agar terbuka sebagai aplikasi mandiri.</>
      ]

      return (
        <div className="pwa-guide-card">
          <div className="pwa-guide-head">
            <span>Langkah Cepat di Chrome / Edge</span>
          </div>

          <div className="pwa-url-bar-mockup" title="Lokasi ikon pasang di bilah alamat browser">
            <div className="pwa-url-bar-left">
              <Lock size={12} className="text-emerald" />
              <span className="font-mono">{currentHost}</span>
            </div>
            <div className="pwa-url-bar-actions">
              <span className="pwa-mock-install-pill">
                <Download size={12} />
                <span>Pasang</span>
              </span>
              <Star size={13} className="text-dim" />
              <MoreVertical size={13} className="text-dim" />
            </div>
          </div>

          <ol className="pwa-step-cards">
            {desktopSteps.map((text, i) => (
              <li key={i}>
                <span className="pwa-step-num">{i + 1}</span>
                <span>{text}</span>
              </li>
            ))}
          </ol>

          {browserInfo?.isFirefox && (
            <p className="pwa-firefox-note">
              Firefox desktop belum mendukung pemasangan PWA langsung. Buka lewat Chrome atau Edge.
            </p>
          )}
        </div>
      )
    }

    // Android / Mobile Chrome
    if (hasNativePrompt) {
      return (
        <div className="pwa-guide-card">
          <div className="pwa-guide-head">
            <span>Siap Dipasang ke Layar Utama</span>
          </div>
          <p className="pwa-guide-summary">
            Ketuk <strong>Pasang Sekarang</strong> di bawah untuk menambahkan ikon aplikasi SiPIO ke ponsel Anda.
          </p>
        </div>
      )
    }

    const androidSteps = [
      <>Ketuk menu <strong>Titik Tiga (⋮)</strong> di pojok kanan atas Chrome.</>,
      <>Pilih <strong>Pasang Aplikasi</strong> atau <strong>Tambahkan ke Layar Utama</strong>.</>,
      <>Ketuk <strong>Pasang</strong> untuk menyelesaikan pemasangan.</>
    ]

    return (
      <div className="pwa-guide-card">
        <div className="pwa-guide-head">
          <span>Cara Pasang di Android (Chrome)</span>
        </div>
        <ol className="pwa-step-cards">
          {androidSteps.map((text, i) => (
            <li key={i}>
              <span className="pwa-step-num">{i + 1}</span>
              <span>{text}</span>
            </li>
          ))}
        </ol>
      </div>
    )
  }

  return (
    <div
      className="modal-backdrop"
      onClick={onClose}
      role="dialog"
      aria-modal="true"
      aria-labelledby="pwa-install-title"
    >
      <div className="modal-box pwa-install-modal" onClick={(e) => e.stopPropagation()}>
        <div className="pwa-modal-top">
          <div className="pwa-modal-title-group">
            <span className="pwa-modal-title-icon" aria-hidden="true">
              {platform === 'desktop' ? <Monitor size={17} /> : <Smartphone size={17} />}
            </span>
            <div>
              <h2 id="pwa-install-title" className="pwa-modal-heading">
                {platform === 'desktop' ? 'Pasang Aplikasi SiPIO' : 'Pasang SiPIO di Ponsel'}
              </h2>
              <p className="pwa-modal-sub">
                {platform === 'desktop' ? 'Aplikasi Desktop Ringan (PWA)' : 'Aplikasi Web Progresif (PWA)'}
              </p>
            </div>
          </div>

          <button
            type="button"
            className="icon-btn"
            onClick={onClose}
            aria-label="Tutup petunjuk pemasangan"
          >
            <X size={18} />
          </button>
        </div>

        <div className="modal-body pwa-modal-body">
          {/* App Identity Hero Card */}
          <div className="pwa-hero-card">
            <div className="pwa-preview-icon">
              <img src="/sipio-icon.svg" alt="SiPIO Logo" width="44" height="44" />
            </div>
            <div className="pwa-hero-meta">
              <div className="pwa-hero-title-row">
                <h3>SiPIO IoT</h3>
                <span className="pwa-badge-offline">
                  <CheckCircle size={12} /> Offline Ready
                </span>
              </div>
              <p>Sistem Pemantau Kolam &amp; Pakan Ikan Otomatis</p>
            </div>
          </div>

          {/* 2 Compact Benefit Tiles */}
          <div className="pwa-benefits-grid">
            <div className="pwa-benefit-tile">
              <span className="pwa-benefit-icon">
                <Zap size={16} />
              </span>
              <div>
                <strong>Akses 1-Klik</strong>
                <p>
                  {platform === 'desktop'
                    ? 'Langsung dari Desktop atau Taskbar.'
                    : 'Buka instan dari Layar Utama.'}
                </p>
              </div>
            </div>

            <div className="pwa-benefit-tile">
              <span className="pwa-benefit-icon">
                <WifiOff size={16} />
              </span>
              <div>
                <strong>Cache Mandiri</strong>
                <p>Tetap ringan dibuka di area kolam.</p>
              </div>
            </div>
          </div>

          {/* Feedback Alert */}
          {feedback && (
            <div className={`pwa-feedback-alert ${feedback.type}`} role="status">
              <AlertCircle size={17} style={{ flexShrink: 0, marginTop: '2px' }} />
              <span>{feedback.message}</span>
            </div>
          )}

          {/* Platform Specific Steps */}
          {renderSteps()}
        </div>

        <div className="modal-footer pwa-modal-footer">
          <button
            type="button"
            className="pwa-copy-btn"
            onClick={handleCopyLink}
            title="Salin alamat web SiPIO"
          >
            {copied ? <Check size={14} className="text-emerald" /> : <Copy size={14} />}
            <span>{copied ? 'Tersalin!' : 'Salin Link'}</span>
          </button>

          <div className="pwa-footer-actions">
            <button type="button" className="btn-secondary" onClick={onClose}>
              {isInstalled || platform === 'ios' ? 'Tutup' : 'Nanti Saja'}
            </button>

            {!isInstalled && platform !== 'ios' && (
              <button
                type="button"
                className="btn-primary pwa-cta-btn"
                onClick={handleAction}
                disabled={isAttempting}
              >
                <Download size={15} />
                <span>
                  {isAttempting
                    ? 'Menghubungkan...'
                    : hasNativePrompt
                    ? 'Pasang Sekarang'
                    : 'Pasang Otomatis'}
                </span>
              </button>
            )}
          </div>
        </div>
      </div>
    </div>
  )
}
