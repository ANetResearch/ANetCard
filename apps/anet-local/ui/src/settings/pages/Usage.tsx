// 用量 (诊断): calls over 24 hours, 7 days or 30 days. F2 Hairline Line (hourly, or daily up to 7 days) or F3 Hairline Area
// (30 days); F5 Tick Rows by service; F4 Tick Donut by kind of caller; lieflat tables by capability, by caller and the
// most recent calls.
import * as React from 'react'
import { useQuery } from '@/api/store'
import type { Card, CallerUsage, Status, Usage } from '@/api/types'
import { HairlineArea } from '@/charts/lieflat/HairlineArea'
import { HairlineLine } from '@/charts/lieflat/HairlineLine'
import { TickDonut } from '@/charts/lieflat/TickDonut'
import { TickRows, tickUnit } from '@/charts/lieflat/TickRows'
import { ChartFrame } from '@/charts/lieflat/core'
import { CALLER_KIND, CAPABILITY_SERVICE, CAPABILITY_TITLE, ENGINE_TITLE, SERVICE_TITLE } from '@/copy'
import { T } from '@/text'
import { ago, bytes, clock, clockS, day, dayShort, int, ms, pct, shortAid, stamp } from '@/lib/format'
import { Table, TableBody, TableCell, TableFooter, TableHead, TableHeader, TableRow } from '@/ui/components/ui/table'
import { Tooltip, TooltipContent, TooltipTrigger } from '@/ui/components/ui/tooltip'
import { useNow } from '@/ui/common/hooks'
import { Section } from '@/ui/common/parts'
import { StatusWord } from '@/ui/common/status'
import { Icon } from '@/ui/icons'
import { SubtleNumber } from '@/ui/motion/motion'
import { EmptyState, Loaded, Readout, Readouts, Segmented } from '../shared'

const KIND_SHORT: Record<string, string> = { card: '设备', peer: '用户', local: '本机' }

const RANGES = [
  { id: '24', hours: 24, label: '24 小时', span: '最近 24 小时' },
  { id: '168', hours: 168, label: '7 天', span: '最近 7 天' },
  { id: '720', hours: 720, label: '30 天', span: '最近 30 天' },
] as const

export function UsageBody() {
  const [hours, setHours] = React.useState<number>(24)
  const q = useQuery<Usage>(`/api/usage?hours=${hours}`, 5000)
  const status = useQuery<Status>('/api/status')
  const range = RANGES.find((r) => r.hours === hours)!
  return (
    <>
      <div className="flex items-center justify-between gap-4">
        <Segmented value={range.id} options={RANGES} onChange={(v) => setHours(Number(v))} label="时间范围" size="sm" />
        <span className="text-hud-sub text-muted-foreground">{hours <= 24 ? '按小时统计' : '按天统计'}。{T['diagnostics.usage_desc']}</span>
      </div>
      <Loaded q={q}>{(u) => <UsageData u={u} range={range} cards={status.data?.cards ?? []} />}</Loaded>
    </>
  )
}

function UsageData({ u, range, cards }: { u: Usage; range: (typeof RANGES)[number]; cards: Card[] }) {
  const now = useNow(5000)
  const daily = u.hours > 24
  const s = u.series
  const peak = s.reduce((b, p) => (p.calls > b.calls ? p : b), s[0] ?? { t: 0, calls: 0, failures: 0 })
  const points = s.map((p) => {
    const d = new Date(p.t * 1000)
    return {
      v: p.calls,
      hollow: daily && (d.getDay() === 0 || d.getDay() === 6),
      tip: `${daily ? day(p.t) : `${clock(p.t)} 起 1 小时`} · ${int(p.calls)} 次${p.failures ? ` · 失败 ${p.failures} 次` : ''}`,
    }
  })
  const xLabels: Array<[number, string]> = s.length > 1 ? [[0, daily ? dayShort(s[0].t) : clock(s[0].t)], [Math.floor((s.length - 1) / 2), daily ? dayShort(s[Math.floor((s.length - 1) / 2)].t) : clock(s[Math.floor((s.length - 1) / 2)].t)], [s.length - 1, daily ? '今天' : '现在']] : []
  const when = daily ? day(peak.t) : `${clock(peak.t)} 这一小时`
  const title = u.totals.calls ? `${range.span}共 ${int(u.totals.calls)} 次调用，${when}最多` : `${range.span}没有调用`
  const subtitle = `每点 = 1 ${daily ? '天' : '小时'}${daily ? ' · 空心 = 周末' : ''} · 峰值 ${int(peak.calls)} 次`

  // F5: calls per service (capabilities grouped), at most 8 rows
  const byService = new Map<string, number>()
  for (const c of u.byCapability) {
    const k = CAPABILITY_SERVICE[c.capability] ?? c.capability
    byService.set(k, (byService.get(k) ?? 0) + c.calls)
  }
  let svcRows = [...byService.entries()].filter(([, v]) => v > 0).sort((a, b) => b[1] - a[1])
  if (svcRows.length > 8) svcRows = [...svcRows.slice(0, 7), ['other', svcRows.slice(7).reduce((a, [, v]) => a + v, 0)]]
  const maxSvc = svcRows[0]?.[1] ?? 0
  const unit = tickUnit(maxSvc, 60)

  // F4: callers by kind
  const kinds = (['card', 'peer', 'local'] as const).map((k) => ({ key: k, label: KIND_SHORT[k], value: u.byCaller.filter((c) => c.caller_kind === k).reduce((a, c) => a + c.calls, 0) }))
  const callerTotal = kinds.reduce((a, k) => a + k.value, 0)
  const lead = [...kinds].sort((a, b) => b.value - a.value)[0]

  return (
    <>
      <Readouts>
        <Readout label="调用" value={<span className="tnum"><SubtleNumber value={u.totals.calls} /></span>} sub={range.span} />
        <Readout label="失败" value={<span className="tnum"><SubtleNumber value={u.totals.failures} /></span>} sub={u.totals.calls ? `失败率 ${pct(u.totals.failures, u.totals.calls)}` : '无调用'} />
        <Readout label="平均耗时" value={<span className="tnum"><SubtleNumber value={u.totals.avgMs} format={(n) => ms(n)} /></span>} sub="全部能力" />
        <Readout
          label="调用方"
          value={<span className="tnum"><SubtleNumber value={u.byCaller.length} /></span>}
          sub={`${kinds[0].value ? `${u.byCaller.filter((c) => c.caller_kind === 'card').length} 台设备` : '无设备调用'} · ${u.byCaller.filter((c) => c.caller_kind === 'peer').length} 位用户`}
        />
      </Readouts>

      <Section title={title} description={subtitle}>
        {u.totals.calls === 0 ? (
          <EmptyState icon="usage" title="尚无调用记录" description="本人设备、指定用户或本机调用服务后，用量将显示在这里。" />
        ) : (
          <ChartFrame source={`数据来源：本机调用记录 · ${daily ? '按本地日期' : '按本地时间'}汇总`} className="gap-1">
            {u.hours >= 720 ? (
              <HairlineArea key={u.hours} points={points} height={180} xLabels={xLabels} valueLabel={(v) => int(v)} ariaLabel={`${range.span}每天调用次数`} />
            ) : (
              <HairlineLine key={u.hours} points={points} height={180} xLabels={xLabels} valueLabel={(v) => int(v)} ariaLabel={`${range.span}调用次数`} />
            )}
          </ChartFrame>
        )}
      </Section>

      {u.totals.calls ? (
        <div className="grid grid-cols-[minmax(0,1.25fr)_minmax(0,1fr)] gap-6">
          <Section title={svcRows.length ? `${SERVICE_TITLE[svcRows[0][0]] ?? svcRows[0][0]}调用最多` : '按服务'} description={`1 刻度 = ${int(unit)} 次 · 每 5 刻度一个圆点 · ${range.span}`}>
            <TickRows
              key={`${u.hours}-${unit}`}
              rows={svcRows.map(([k, v], i) => ({ key: k, label: k === 'other' ? '其他' : SERVICE_TITLE[k] ?? k, value: v, display: int(v), hero: i === 0, tip: `${int(v)} 次调用` }))}
              unit={unit}
              labelWidth={64}
              ariaLabel="按服务的调用次数"
            />
          </Section>
          <Section
            title={callerTotal ? `${CALLER_KIND[lead.key]} 发起了${pct(lead.value, callerTotal, 0) === '100%' ? '全部' : ` ${pct(lead.value, callerTotal, 0)} 的`}调用` : '按调用方'}
            description="1 刻度 = 1% · 设备 = ANet Card 与手机 · 用户 = ANet 用户"
          >
            <TickDonut key={u.hours} parts={kinds} center={int(callerTotal)} centerSub="次调用" height={210} ariaLabel="按调用方类型的调用占比" />
          </Section>
        </div>
      ) : null}

      <CapabilityTable u={u} />
      <CallerTable callers={u.byCaller} cards={cards} now={now} />
      <RecentTable u={u} cards={cards} now={now} />
    </>
  )
}

function CapabilityTable({ u }: { u: Usage }) {
  const rows = u.byCapability
  if (!rows.length) return null
  const top = rows.reduce((b, r) => (r.calls > b.calls ? r : b), rows[0])
  const sum = (k: 'calls' | 'failures' | 'bytes_in' | 'bytes_out' | 'units') => rows.reduce((a, r) => a + (r[k] ?? 0), 0)
  return (
    <Section title="按能力" description={T['usage.by_capability']} flush>
      <div data-lf-table="" className="px-5 pt-1 pb-2">
        <Table>
          <TableHeader>
            <TableRow>
              <TableHead className="h-8 px-0 text-[11px]">能力</TableHead>
              <TableHead className="h-8 text-[11px]" data-num="">调用</TableHead>
              <TableHead className="h-8 text-[11px]" data-num="">失败</TableHead>
              <TableHead className="h-8 text-[11px]" data-num="">平均耗时</TableHead>
              <TableHead className="h-8 text-[11px]" data-num="">最长耗时</TableHead>
              <TableHead className="h-8 text-[11px]" data-num="">输入</TableHead>
              <TableHead className="h-8 text-[11px]" data-num="">输出</TableHead>
              <TableHead className="h-8 pr-0 text-[11px]" data-num="">计量</TableHead>
            </TableRow>
          </TableHeader>
          <TableBody>
            {rows.map((r) => (
              <TableRow key={r.capability}>
                <TableCell className="px-0 py-1.5">
                  <span className="flex flex-col">
                    <span className="text-ed-value">{CAPABILITY_TITLE[r.capability] ?? r.capability}</span>
                    <span className="num text-[10px] leading-4 text-muted-foreground">{r.capability}</span>
                  </span>
                </TableCell>
                <TableCell className="tnum py-1.5 text-ed-value" data-num="" data-hot={r === top ? '' : undefined}>
                  {int(r.calls)}
                </TableCell>
                <TableCell className="tnum py-1.5 text-ed-value" data-num="">
                  {r.failures ? int(r.failures) : <span className="text-muted-foreground">0</span>}
                </TableCell>
                <TableCell className="tnum py-1.5 text-ed-value" data-num="">
                  {ms(r.avg_ms)}
                </TableCell>
                <TableCell className="tnum py-1.5 text-ed-value" data-num="">
                  {ms(r.max_ms)}
                </TableCell>
                <TableCell className="tnum py-1.5 text-ed-value" data-num="">
                  {bytes(r.bytes_in)}
                </TableCell>
                <TableCell className="tnum py-1.5 text-ed-value" data-num="">
                  {bytes(r.bytes_out)}
                </TableCell>
                <TableCell className="tnum py-1.5 pr-0 text-ed-value" data-num="">
                  {int(r.units)}
                </TableCell>
              </TableRow>
            ))}
          </TableBody>
          <TableFooter className="bg-transparent">
            <TableRow>
              <TableCell className="px-0 py-2 text-ed-value">合计</TableCell>
              <TableCell className="tnum py-2 text-ed-value" data-num="">{int(sum('calls'))}</TableCell>
              <TableCell className="tnum py-2 text-ed-value" data-num="">{int(sum('failures'))}</TableCell>
              <TableCell className="tnum py-2 text-ed-value" data-num="">{ms(u.totals.avgMs)}</TableCell>
              <TableCell className="py-2" />
              <TableCell className="tnum py-2 text-ed-value" data-num="">{bytes(sum('bytes_in'))}</TableCell>
              <TableCell className="tnum py-2 text-ed-value" data-num="">{bytes(sum('bytes_out'))}</TableCell>
              <TableCell className="tnum py-2 pr-0 text-ed-value" data-num="">{int(sum('units'))}</TableCell>
            </TableRow>
          </TableFooter>
        </Table>
      </div>
    </Section>
  )
}

function callerName(c: { caller: string; caller_kind: string }, cards: Card[]): React.ReactNode {
  if (c.caller_kind === 'local') return '本机（ANet Local）'
  if (c.caller_kind === 'card') {
    const card = cards.find((x) => x.id === c.caller)
    return (
      <>
        {card?.name ? `${card.name} ` : card?.kind === 'phone' ? '手机 ' : 'ANet Card '}
        <span className="num text-muted-foreground">{c.caller}</span>
      </>
    )
  }
  return (
    <Tooltip>
      <TooltipTrigger render={<span className="num cursor-default" />}>{shortAid(c.caller)}</TooltipTrigger>
      <TooltipContent className="num max-w-none">{c.caller}</TooltipContent>
    </Tooltip>
  )
}

function CallerTable({ callers, cards, now }: { callers: CallerUsage[]; cards: Card[]; now: number }) {
  if (!callers.length) return null
  return (
    <Section title="按调用方" description={T['usage.by_caller']} flush>
      <div data-lf-table="" className="px-5 pt-1 pb-2">
        <Table>
          <TableHeader>
            <TableRow>
              <TableHead className="h-8 px-0 text-[11px]">调用方</TableHead>
              <TableHead className="h-8 text-[11px]">类型</TableHead>
              <TableHead className="h-8 text-[11px]" data-num="">调用</TableHead>
              <TableHead className="h-8 text-[11px]" data-num="">失败</TableHead>
              <TableHead className="h-8 pr-0 text-[11px]" data-num="">最近调用</TableHead>
            </TableRow>
          </TableHeader>
          <TableBody>
            {callers.map((c) => (
              <TableRow key={`${c.caller_kind}:${c.caller}`}>
                <TableCell className="px-0 py-2 text-ed-value">{callerName(c, cards)}</TableCell>
                <TableCell className="py-2 text-ed-value text-muted-foreground">{CALLER_KIND[c.caller_kind] ?? c.caller_kind}</TableCell>
                <TableCell className="tnum py-2 text-ed-value" data-num="">{int(c.calls)}</TableCell>
                <TableCell className="tnum py-2 text-ed-value" data-num="">{int(c.failures ?? 0)}</TableCell>
                <TableCell className="py-2 pr-0 text-ed-value text-muted-foreground" data-num="">{ago(c.last, now)}</TableCell>
              </TableRow>
            ))}
          </TableBody>
        </Table>
      </div>
    </Section>
  )
}

function RecentTable({ u, cards, now }: { u: Usage; cards: Card[]; now: number }) {
  if (!u.recent.length) return null
  return (
    <Section title="最近调用" description={`最近 ${u.recent.length} 次调用，不受时间范围影响。`} flush>
      <div data-lf-table="" className="px-5 pt-1 pb-2">
        <Table>
          <TableHeader>
            <TableRow>
              <TableHead className="h-8 px-0 text-[11px]">时间</TableHead>
              <TableHead className="h-8 text-[11px]">能力</TableHead>
              <TableHead className="h-8 text-[11px]">调用方</TableHead>
              <TableHead className="h-8 text-[11px]">引擎</TableHead>
              <TableHead className="h-8 text-[11px]" data-num="">耗时</TableHead>
              <TableHead className="h-8 pr-0 text-[11px]">结果</TableHead>
            </TableRow>
          </TableHeader>
          <TableBody>
            {u.recent.map((r, i) => {
              const ok = r.ok === true || r.ok === 1
              return (
                <TableRow key={`${r.at}-${i}`}>
                  <TableCell className="num px-0 py-1.5 text-ed-value text-muted-foreground">
                    <Tooltip>
                      <TooltipTrigger render={<span className="cursor-default" />}>{now - r.at < 86400 ? clockS(r.at) : stamp(r.at)}</TooltipTrigger>
                      <TooltipContent>{`${stamp(r.at)} · ${ago(r.at, now)}`}</TooltipContent>
                    </Tooltip>
                  </TableCell>
                  <TableCell className="py-1.5 text-ed-value">
                    {CAPABILITY_TITLE[r.capability] ?? r.capability}
                    <span className="num ml-1.5 text-[10px] text-muted-foreground">{r.capability}</span>
                  </TableCell>
                  <TableCell className="py-1.5 text-ed-value">{callerName(r, cards)}</TableCell>
                  <TableCell className="py-1.5 text-ed-value text-muted-foreground">{ENGINE_TITLE[r.engine] ?? r.engine}</TableCell>
                  <TableCell className="tnum py-1.5 text-ed-value" data-num="">{ms(r.ms)}</TableCell>
                  <TableCell className="py-1.5 pr-0">
                    {ok ? (
                      <span className="inline-flex items-center gap-1 text-hud-sub text-muted-foreground">
                        <Icon icon="check" className="size-3" />
                        成功
                      </span>
                    ) : (
                      <StatusWord tone="error" word="失败" reason={r.error ? `错误代码 ${r.error}` : undefined} />
                    )}
                  </TableCell>
                </TableRow>
              )
            })}
          </TableBody>
        </Table>
      </div>
    </Section>
  )
}
