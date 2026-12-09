// 通用: startup and interface preferences (launch at login, start the local model automatically, reduce motion), then
// the product (brand marks per the brand rules, version, uptime, data folder and log) and the licences, including the
// lieflat-charts note.
import { mutate, useQuery } from '@/api/store'
import type { Settings, Status } from '@/api/types'
import { T } from '@/text'
import { duration } from '@/lib/format'
import { Alert, AlertDescription, AlertTitle } from '@/ui/components/ui/alert'
import { Button } from '@/ui/components/ui/button'
import { Table, TableBody, TableCell, TableHead, TableHeader, TableRow } from '@/ui/components/ui/table'
import { useAction } from '@/ui/common/hooks'
import { appAction, NetworkBadge, PathRow, Section, Smiley } from '@/ui/common/parts'
import { Icon } from '@/ui/icons'
import { setReduceMotionSetting } from '@/ui/motion/tier'
import type { PageProps } from '../Settings'
import { Facts, PageIntro, SwitchRow } from '../shared'

const LICENSES: Array<[string, string, string]> = [
  ['React', '界面框架', 'MIT'],
  ['Base UI', '交互组件', 'MIT'],
  ['shadcn/ui（base-mira）', '组件样式', 'MIT'],
  ['Tailwind CSS', '样式', 'MIT'],
  ['class-variance-authority · cn · tw-animate-css', '样式工具', 'Apache-2.0 · MIT · MIT'],
  ['morphicons', '图标与形变', 'MIT'],
  ['Lucide', '图标数据', 'ISC'],
  ['Inter · JetBrains Mono', '字体', 'SIL OFL 1.1'],
  ['transitions.dev', '过渡效果', '免费版条款：允许商业使用，不得作为过渡库再分发'],
  ['lieflat-charts', '图表与表格样式', 'PolyForm Noncommercial 1.0.0'],
  ['ANet Relay 界面部件', '图标与状态部件', 'ANet Open Source License'],
]

export function GeneralPage(_: PageProps) {
  const { data: s } = useQuery<Settings>('/api/settings', 0)
  const { data: status } = useQuery<Status>('/api/status')
  const [save] = useAction((patch: Partial<Settings>) => mutate('/api/settings', patch, '/api/settings'))
  return (
    <>
      <PageIntro text={T['general.intro']} />
      <Section title="启动与界面" flush>
        <div className="flex flex-col divide-y divide-border">
          <SwitchRow
            title="登录时启动"
            description={T['general.launch_at_login']}
            checked={!!s?.launchAtLogin}
            disabled={!s || s.launchAtLogin === undefined}
            onChange={(v) => void save({ launchAtLogin: v })}
          />
          <SwitchRow
            title="自动启动本机大模型"
            description={T['general.llm_autostart']}
            checked={!!s?.['llm.autostart']}
            disabled={!s}
            onChange={(v) => void save({ 'llm.autostart': v })}
          />
          <SwitchRow
            title="减少动态效果"
            description={T['general.reduce_motion']}
            checked={!!s?.['ui.reduceMotion']}
            disabled={!s}
            onChange={(v) => {
              setReduceMotionSetting(v)
              void save({ 'ui.reduceMotion': v })
            }}
          />
          <SwitchRow
            title="局域网唤醒卡片"
            description={T['general.wake_cards']}
            checked={s?.['inbox.wakeCards'] !== false}
            disabled={!s}
            onChange={(v) => void save({ 'inbox.wakeCards': v })}
          />
        </div>
      </Section>

      <Section title="关于" flush>
        <div className="flex items-center gap-6 px-6 py-5">
          <div className="flex min-w-0 flex-col gap-3">
            <div className="flex items-center gap-3.5">
              <Smiley size={40} />
              <div className="flex flex-col gap-0.5">
                <span className="text-ed-title font-[600]">ANet Local</span>
                <span className="num text-hud-sub text-muted-foreground">版本 {s?.version ?? status?.version ?? '—'}</span>
              </div>
            </div>
            <p className="max-w-[54ch] text-hud-sub text-muted-foreground">{T['general.about']}</p>
          </div>
          <div className="ml-auto flex shrink-0 flex-col items-center gap-1">
            <NetworkBadge width={168} />
            <Button variant="link" size="xs" className="h-auto px-0 text-hud-sub text-brand-text" onClick={() => void appAction('open-url', { url: 'https://agentnetwork.org.cn' })}>
              agentnetwork.org.cn
            </Button>
          </div>
        </div>
        <div className="border-t border-border">
          <Facts
            labelWidth="w-20"
            rows={[
              ['已运行', <span>{status ? duration(status.uptime) : '—'}</span>],
              ['数据目录', s ? <PathRow path={s.dataDir} /> : '—'],
              ['日志', s ? <PathRow path={s.log} /> : '—'],
            ]}
          />
        </div>
      </Section>

      <Section title="开源许可" description="ANet Local 的界面使用以下组件与资源。" flush>
        <div data-lf-table="" className="px-5 pt-1 pb-2">
          <Table>
            <TableHeader>
              <TableRow>
                <TableHead className="h-9 px-0 text-[11px]">组件</TableHead>
                <TableHead className="h-9 text-[11px]">用途</TableHead>
                <TableHead className="h-9 pr-0 text-[11px]">许可</TableHead>
              </TableRow>
            </TableHeader>
            <TableBody>
              {LICENSES.map(([name, use, lic]) => (
                <TableRow key={name}>
                  <TableCell className="px-0 py-1.5 text-ed-value">{name}</TableCell>
                  <TableCell className="py-1.5 text-ed-value text-muted-foreground">{use}</TableCell>
                  <TableCell className="py-1.5 pr-0 text-ed-value whitespace-normal">{lic}</TableCell>
                </TableRow>
              ))}
            </TableBody>
          </Table>
        </div>
        <div className="px-5 pb-4">
          <Alert>
            <Icon icon="info" />
            <AlertTitle>lieflat-charts 仅限非商业使用</AlertTitle>
            <AlertDescription>
              图表与表格样式移植自 lieflat-charts，采用 PolyForm Noncommercial 1.0.0 许可。商业发行或产品集成需另行向 lieflat.work 取得授权。
            </AlertDescription>
          </Alert>
        </div>
      </Section>
    </>
  )
}
