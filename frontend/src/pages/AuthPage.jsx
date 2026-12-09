import React, { useState } from 'react'
import { Fish, Mail, Lock, User, Eye, EyeOff, Sun, Moon, LogIn, UserPlus, AlertCircle } from 'lucide-react'
import { api } from '../services/api'

export function AuthPage({ onAuthSuccess, theme, toggleTheme }) {
  const [mode, setMode] = useState('login') // 'login' | 'register'
  const [name, setName] = useState('')
  const [email, setEmail] = useState('')
  const [password, setPassword] = useState('')
  const [confirmPassword, setConfirmPassword] = useState('')
  const [showPassword, setShowPassword] = useState(false)
  const [loading, setLoading] = useState(false)
  const [error, setError] = useState('')

  const switchMode = (nextMode) => {
    setMode(nextMode)
    setError('')
  }

  const handleSubmit = async (e) => {
    e.preventDefault()
    setError('')

    const cleanEmail = email.trim().toLowerCase()
    if (!cleanEmail || !cleanEmail.includes('@')) {
      setError('Masukkan alamat email yang valid.')
      return
    }

    if (mode === 'register') {
      if (name.trim().length < 2) {
        setError('Nama lengkap minimal 2 karakter.')
        return
      }
      if (password.length < 6) {
        setError('Kata sandi minimal 6 karakter.')
        return
      }
      if (password !== confirmPassword) {
        setError('Konfirmasi kata sandi tidak cocok.')
        return
      }
    } else if (!password) {
      setError('Masukkan kata sandi Anda.')
      return
    }

    setLoading(true)
    try {
      const result = mode === 'register'
        ? await api.register({ name: name.trim(), email: cleanEmail, password })
        : await api.login({ email: cleanEmail, password })

      onAuthSuccess(result)
    } catch (err) {
      if (err.name === 'AbortError' || err.message?.includes('Failed to fetch')) {
        setError('Tidak dapat terhubung ke server backend SiPIO. Pastikan server FastAPI aktif.')
      } else {
        setError(err.message || 'Gagal memproses autentikasi.')
      }
    } finally {
      setLoading(false)
    }
  }

  return (
    <div className="auth-page">
      <div className="auth-decor" aria-hidden="true">
        <span className="auth-shape auth-shape-square" />
        <span className="auth-shape auth-shape-dot-top" />
        <span className="auth-shape auth-shape-ring-top" />
        <span className="auth-shape auth-shape-dot-blue" />
        <span className="auth-shape auth-shape-dot-bottom" />
        <span className="auth-shape auth-shape-diamond" />

        <svg
          className="auth-blob auth-blob-left"
          viewBox="0 0 520 460"
          fill="none"
          xmlns="http://www.w3.org/2000/svg"
        >
          <defs>
            <linearGradient id="sipioBlobLeft" x1="60" y1="40" x2="430" y2="430" gradientUnits="userSpaceOnUse">
              <stop offset="0%" stopColor="#a7c7fb" />
              <stop offset="55%" stopColor="#81d2f7" />
              <stop offset="100%" stopColor="#5ed1f0" />
            </linearGradient>
          </defs>
          <path
            d="M397.6 58.3C447.8 92.7 438.4 185.1 452.9 266.8C467.4 348.5 505.8 419.5 462.6 447.4C419.4 475.3 294.6 460.1 206.1 410.8C117.6 361.5 65.4 278.1 35.1 217.5C4.8 156.9 -3.6 119.1 42.1 77.7C87.8 36.3 187.6 -8.7 268.2 1.2C348.8 11.1 347.4 23.9 397.6 58.3Z"
            fill="url(#sipioBlobLeft)"
          />
        </svg>

        <svg
          className="auth-blob auth-blob-right-clean"
          viewBox="0 0 420 340"
          fill="none"
          xmlns="http://www.w3.org/2000/svg"
        >
          <defs>
            <linearGradient id="sipioBlobRightClean" x1="20" y1="210" x2="400" y2="70" gradientUnits="userSpaceOnUse">
              <stop offset="0%" stopColor="#a9ddfc" />
              <stop offset="100%" stopColor="#88b8fa" />
            </linearGradient>
          </defs>
          <path
            d="M420 12C330 28 212 52 132 82C46 114 -4 176 14 234C32 292 104 308 158 266C198 235 224 196 266 208C308 220 320 318 372 326C408 331 420 280 420 220V12Z"
            fill="url(#sipioBlobRightClean)"
          />
        </svg>
      </div>

      <button
        type="button"
        className="icon-btn auth-theme-btn"
        onClick={toggleTheme}
        aria-label={theme === 'dark' ? 'Ganti ke mode terang' : 'Ganti ke mode gelap'}
        title={theme === 'dark' ? 'Mode Siang' : 'Mode Malam'}
      >
        {theme === 'dark' ? <Sun size={18} /> : <Moon size={18} />}
      </button>

      <div className="auth-card-stage">
        <span className="auth-shape auth-shape-ring-card" aria-hidden="true" />

        <div className="auth-card">
          <div className="auth-header">
            <div className="auth-brand-row">
              <span className="auth-logo" aria-hidden="true">
                <Fish size={22} />
              </span>
              <h1 className="auth-title">SiPIO</h1>
            </div>
            <p className="auth-subtitle">
              smart pond &amp; fish feeder
            </p>
          </div>

          <div className="auth-tabs" role="tablist" aria-label="Pilih mode autentikasi">
            <button
              type="button"
              role="tab"
              aria-selected={mode === 'login'}
              className={`auth-tab ${mode === 'login' ? 'active' : ''}`}
              onClick={() => switchMode('login')}
            >
              <LogIn size={15} />
              <span>Masuk</span>
            </button>
            <button
              type="button"
              role="tab"
              aria-selected={mode === 'register'}
              className={`auth-tab ${mode === 'register' ? 'active' : ''}`}
              onClick={() => switchMode('register')}
            >
              <UserPlus size={15} />
              <span>Daftar</span>
            </button>
          </div>

          {error && (
            <div className="auth-error" role="alert">
              <AlertCircle size={16} />
              <span>{error}</span>
            </div>
          )}

          <form className="auth-form" onSubmit={handleSubmit} noValidate>
            {mode === 'register' && (
              <div className="auth-field">
                <label htmlFor="auth-name">Nama Lengkap</label>
                <div className="auth-input-wrap">
                  <User size={15} className="auth-input-icon" />
                  <input
                    id="auth-name"
                    type="text"
                    autoComplete="name"
                    placeholder="Contoh: Budi Santoso"
                    value={name}
                    onChange={(e) => setName(e.target.value)}
                    disabled={loading}
                    required
                  />
                </div>
              </div>
            )}

            <div className="auth-field">
              <label htmlFor="auth-email">Email</label>
              <div className="auth-input-wrap">
                <Mail size={15} className="auth-input-icon" />
                <input
                  id="auth-email"
                  type="email"
                  autoComplete="email"
                  placeholder="nama@email.com"
                  value={email}
                  onChange={(e) => setEmail(e.target.value)}
                  disabled={loading}
                  required
                />
              </div>
            </div>

            <div className="auth-field">
              <label htmlFor="auth-password">Kata Sandi</label>
              <div className="auth-input-wrap">
                <Lock size={15} className="auth-input-icon" />
                <input
                  id="auth-password"
                  type={showPassword ? 'text' : 'password'}
                  autoComplete={mode === 'register' ? 'new-password' : 'current-password'}
                  placeholder={mode === 'register' ? 'Minimal 6 karakter' : 'Masukkan kata sandi'}
                  value={password}
                  onChange={(e) => setPassword(e.target.value)}
                  disabled={loading}
                  required
                />
                <button
                  type="button"
                  className="auth-eye-btn"
                  onClick={() => setShowPassword((prev) => !prev)}
                  aria-label={showPassword ? 'Sembunyikan kata sandi' : 'Lihat kata sandi'}
                  tabIndex={-1}
                >
                  {showPassword ? <EyeOff size={16} /> : <Eye size={16} />}
                </button>
              </div>
            </div>

            {mode === 'register' && (
              <div className="auth-field">
                <label htmlFor="auth-confirm-password">Konfirmasi Kata Sandi</label>
                <div className="auth-input-wrap">
                  <Lock size={15} className="auth-input-icon" />
                  <input
                    id="auth-confirm-password"
                    type={showPassword ? 'text' : 'password'}
                    autoComplete="new-password"
                    placeholder="Ulangi kata sandi"
                    value={confirmPassword}
                    onChange={(e) => setConfirmPassword(e.target.value)}
                    disabled={loading}
                    required
                  />
                </div>
              </div>
            )}

            <button
              type="submit"
              className="auth-submit-btn"
              disabled={loading}
            >
              {loading
                ? (mode === 'register' ? 'Mendaftarkan...' : 'Memverifikasi...')
                : (mode === 'register' ? 'BUAT AKUN' : 'MASUK')}
            </button>
          </form>

          <p className="auth-switch-hint">
            {mode === 'login' ? (
              <>
                Belum punya akun?{' '}
                <button type="button" className="auth-switch-link" onClick={() => switchMode('register')}>
                  Daftar di sini
                </button>
              </>
            ) : (
              <>
                Sudah punya akun?{' '}
                <button type="button" className="auth-switch-link" onClick={() => switchMode('login')}>
                  Masuk sekarang
                </button>
              </>
            )}
          </p>
        </div>
      </div>
    </div>
  )
}
