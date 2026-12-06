// The calls native code makes into the page (main.swift WebPanel): __anetChanged, __anetVisible, __anetNavigate,
// __anetMotion, and the page-level behaviour of a native surface: no context menu, no pinch zoom, Esc closes the
// menu-bar panel.
import { forceMotionTier } from '@/ui/motion/tier'
import { isNative, post } from './client'
import { refreshAll, setVisible } from './store'

export type Route = '/panel' | '/settings'

/** '/panel' or '/settings' (injected by the app; in a browser from the hash, #/panel or #/settings/<page>). */
export function currentRoute(): Route {
  const injected = window.__ANET_LOCAL__?.route
  const hash = location.hash.replace(/^#/, '')
  const r = injected || hash || '/panel'
  return r.startsWith('/settings') ? '/settings' : '/panel'
}

/** The settings page named in the hash (#/settings/usage, #/settings/comms.tasks), for previews. */
export function hashPage(): string | null {
  const m = location.hash.match(/^#\/settings\/([a-z]+(?:\.[a-z]+)?)/)
  return m ? m[1] : null
}

const navListeners = new Set<(page: string) => void>()
// A request that arrives before the settings page has mounted (the window was just created) is kept and replayed.
let pendingNav: string | null = null
export function onNavigate(l: (page: string) => void): () => void {
  navListeners.add(l)
  if (pendingNav) {
    const p = pendingNav
    pendingNav = null
    l(p)
  }
  return () => navListeners.delete(l)
}

export function installNativeHooks(route: Route) {
  window.__anetChanged = () => refreshAll()
  window.__anetVisible = (v: boolean) => {
    setVisible(!!v)
    window.dispatchEvent(new CustomEvent('anet:popover', { detail: v ? 'open' : 'close' }))
  }
  window.__anetMotion = (tier: string | null) => forceMotionTier(tier)
  window.__anetNavigate = (page: string) => {
    if (navListeners.size === 0) pendingNav = page
    for (const l of navListeners) l(page)
  }
  document.addEventListener('visibilitychange', () => setVisible(document.visibilityState !== 'hidden'))

  // a native surface: no context menu, no pinch or double-tap zoom
  document.addEventListener('contextmenu', (e) => {
    const t = e.target as HTMLElement | null
    if (!t?.closest('input, textarea')) e.preventDefault()
  })
  for (const type of ['gesturestart', 'gesturechange']) document.addEventListener(type, (e) => e.preventDefault(), { passive: false })
  document.addEventListener('wheel', (e) => { if (e.ctrlKey) e.preventDefault() }, { passive: false })

  if (route === '/panel') {
    document.addEventListener('keydown', (e) => {
      if (e.key !== 'Escape' || e.defaultPrevented) return
      const open = document.querySelector('[data-slot$="-content"][data-open], [data-slot="dialog-content"], [data-slot="alert-dialog-content"]')
      if (open) return
      if (isNative()) void post('/api/app/close-panel').catch(() => {})
    })
  }
}
