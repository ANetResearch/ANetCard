// ANet Local UI entry: one bundle, two surfaces. The app injects window.__ANET_LOCAL__.route ('/panel' for the
// menu-bar popover, '/settings' for the settings window); in a browser the hash chooses (#/panel, #/settings/usage).
import { StrictMode, Suspense, lazy } from 'react'
import { createRoot } from 'react-dom/client'
import '@/styles/index.css'
import { currentRoute, installNativeHooks } from '@/api/native'
import { initMotionTier, setReduceMotionSetting } from '@/ui/motion/tier'
import { request } from '@/api/client'
import { Toaster } from '@/ui/components/ui/toast'
import { TooltipProvider } from '@/ui/components/ui/tooltip'
import { Panel } from '@/panel/Panel'

const Settings = lazy(() => import('@/settings/Settings'))

const route = currentRoute()
initMotionTier(location.search)
installNativeHooks(route)
// The app setting "reduce motion" applies to the panel as well as to the settings window.
request<Record<string, unknown>>('GET', '/api/settings')
  .then((s) => setReduceMotionSetting(!!s['ui.reduceMotion']))
  .catch(() => undefined)

createRoot(document.getElementById('root')!).render(
  <StrictMode>
    <TooltipProvider delay={350}>
      <Toaster limit={3}>
        {route === '/settings' ? (
          <Suspense fallback={null}>
            <Settings />
          </Suspense>
        ) : (
          <Panel />
        )}
      </Toaster>
    </TooltipProvider>
  </StrictMode>,
)
