// The settings window (/settings, 960 x 660, min 820 x 560). The window has a transparent 52 pt title bar over the
// page (main.swift: an empty unified toolbar centres the window buttons in it, and a native TitleBar view over the
// band moves the window). The page lays its top band out at that height (window.__ANET_LOCAL__.titleBar): the
// sidebar's band holds the window buttons and the product name, the content's band the page title and two status
// readouts. Nothing in the band is interactive, because the native view takes every click there.
import * as React from 'react'
import { hashPage, onNavigate } from '@/api/native'
import { useQuery } from '@/api/store'
import type { Settings as AppSettings, Status } from '@/api/types'
import { PAGES, nodeState, placeOf, type PageId, type Place } from '@/copy'
import { cn } from '@/lib/utils'
import { ScrollArea } from '@/ui/components/ui/scroll-area'
import { Tabs, TabsList, TabsTrigger } from '@/ui/components/ui/tabs'
import { Smiley } from '@/ui/common/parts'
import { StatusGlyph } from '@/ui/common/status'
import { Icon } from '@/ui/icons'
import { SwapText } from '@/ui/motion/motion'
import { setReduceMotionSetting } from '@/ui/motion/tier'
import { OverviewPage } from './pages/Overview'
import { CardsPage } from './pages/Cards'
import { CommsPage } from './pages/Comms'
import { ServicesPage } from './pages/Services'
import { ModelsPage } from './pages/Models'
import { DataPage } from './pages/Data'
import { DiagnosticsPage } from './pages/Diagnostics'
import { GeneralPage } from './pages/General'

/** What every page body receives: navigation, and its tab for pages that have tabs. */
export interface PageProps {
  go: (to: string) => void
  tab?: string
  setTab: (tab: string) => void
}

const BODIES: Record<PageId, React.ComponentType<PageProps>> = {
  overview: OverviewPage,
  cards: CardsPage,
  comms: CommsPage,
  services: ServicesPage,
  models: ModelsPage,
  data: DataPage,
  diagnostics: DiagnosticsPage,
  general: GeneralPage,
}

const titleBarHeight = () => {
  const h = Number(window.__ANET_LOCAL__?.titleBar)
  return Number.isFinite(h) && h >= 28 ? h : 52
}

export default function Settings() {
  const [place, setPlace] = React.useState<Place>(() => placeOf(hashPage()) ?? { page: 'overview' })
  const go = React.useCallback((to: string) => {
    const p = placeOf(to)
    if (p) setPlace(p)
  }, [])
  React.useEffect(() => onNavigate(go), [go])
  React.useEffect(() => {
    if (!window.__ANET_LOCAL__?.native) history.replaceState(null, '', `${location.search}#/settings/${place.page}${place.tab ? `.${place.tab}` : ''}`)
  }, [place])
  const { data: s } = useQuery<Status>('/api/status')
  const { data: settings } = useQuery<AppSettings>('/api/settings', 0)
  React.useEffect(() => setReduceMotionSetting(!!settings?.['ui.reduceMotion']), [settings])
  const meta = PAGES.find((p) => p.id === place.page)!
  const Body = BODIES[place.page]
  const scroller = React.useRef<HTMLDivElement>(null)
  React.useEffect(() => {
    scroller.current?.querySelector('[data-slot="scroll-area-viewport"]')?.scrollTo({ top: 0 })
  }, [place.page])
  const bar = titleBarHeight()

  return (
    <div className="settings-shell flex h-full" style={{ '--titlebar-h': `${bar}px` } as React.CSSProperties}>
      <aside className="flex w-[var(--sidebar-w)] shrink-0 flex-col bg-sidebar hairline-r">
        <div className="titlebar flex shrink-0 items-center gap-2 pr-3 pl-[var(--traffic-light-w)]" style={{ height: bar }} aria-hidden="true">
          <Smiley size={16} />
          <span className="truncate text-[13px] leading-5 font-[600] tracking-[-0.01em] text-foreground">ANet Local</span>
        </div>
        <Tabs orientation="vertical" value={place.page} onValueChange={(v) => setPlace({ page: v as PageId })} className="min-h-0 flex-1 gap-0">
          <TabsList className="nav-tabs w-full gap-0 bg-transparent px-3 pt-3 pb-0" aria-label="设置">
            {PAGES.map((p, i) => (
              <React.Fragment key={p.id}>
                {i > 0 && PAGES[i - 1].group !== p.group ? <span className="nav-gap" aria-hidden="true" /> : null}
                <TabsTrigger value={p.id} data-page={p.id}>
                  <Icon icon={p.icon} className="size-4" />
                  {p.title}
                </TabsTrigger>
              </React.Fragment>
            ))}
          </TabsList>
        </Tabs>
        <div className="flex flex-col gap-0.5 px-5 pt-3 pb-4">
          <span className="num text-[11px] leading-4 text-muted-foreground">{s ? `ANet Local ${s.version}` : ' '}</span>
        </div>
      </aside>

      <main className="flex min-w-0 flex-1 flex-col bg-background">
        <header className="titlebar flex shrink-0 items-center gap-6 px-8 hairline-b" style={{ height: bar }}>
          <h1 className="text-[15px] leading-6 font-[600] tracking-[-0.01em] text-foreground">
            <SwapText text={meta.title} />
          </h1>
          <TopReadouts s={s} />
        </header>
        <ScrollArea ref={scroller} className="min-h-0 flex-1">
          <div key={place.page} className="page-enter mx-auto flex w-full max-w-[960px] min-w-0 flex-col gap-8 px-8 pt-6 pb-12">
            <Body go={go} tab={place.tab} setTab={(tab) => setPlace({ page: place.page, tab })} />
          </div>
        </ScrollArea>
      </main>
    </div>
  )
}

/** Plain text in the title band: the node state and the paired devices online. */
function TopReadouts({ s }: { s: Status | undefined }) {
  if (!s) return null
  const node = nodeState(s.node)
  const online = s.cards.filter((c) => c.online).length
  return (
    <div className="ml-auto flex shrink-0 items-center gap-5 text-hud-sub text-muted-foreground">
      <span className="flex items-center gap-1.5">
        <StatusGlyph tone={node.tone} />
        <span>节点</span>
        <span className={cn(node.tone === 'on' || node.tone === 'busy' ? 'text-foreground' : undefined)}>{node.word}</span>
      </span>
      <span className="flex items-center gap-1.5">
        <StatusGlyph tone={online ? 'on' : 'off'} />
        <span>设备在线</span>
        <span className="tnum text-foreground">
          {online} / {s.cards.length}
        </span>
      </span>
    </div>
  )
}
