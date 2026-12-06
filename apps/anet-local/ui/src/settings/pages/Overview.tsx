// 概览: four readouts (node, card gateway, cards, local model), the last 24 hours, and what needs attention. Details
// live on the other pages; every readout leads there.
import { useQuery } from '@/api/store'
import type { CardsInfo, Status } from '@/api/types'
import { HairlineLine } from '@/charts/lieflat/HairlineLine'
import { ChartFrame } from '@/charts/lieflat/core'
import { LLM_WORD, SERVICE_ICON, hubWord, nodeState } from '@/copy'
import { T } from '@/text'
import { clock, int, ms, pct } from '@/lib/format'
import { Button } from '@/ui/components/ui/button'
import { Section } from '@/ui/common/parts'
import { StatusGlyph, StatusWord } from '@/ui/common/status'
import { Icon } from '@/ui/icons'
import type { PageProps } from '../Settings'
import { Loaded, PageIntro, Readout, Readouts, Row, Rows } from '../shared'

export function OverviewPage({ go }: PageProps) {
  const q = useQuery<Status>('/api/status')
  return (
    <>
      <PageIntro text={T['overview.intro']} />
      <Loaded q={q}>{(s) => <Overview s={s} go={go} />}</Loaded>
    </>
  )
}

function Overview({ s, go }: { s: Status; go: (to: string) => void }) {
  const node = nodeState(s.node)
  const cards = useQuery<CardsInfo>('/api/cards', 10000)
  const online = s.cards.filter((c) => c.online)
  const llm = LLM_WORD[s.llm.state]
  const { totals, series } = s.usage
  const peak = series.reduce((b, p) => (p.calls > b.calls ? p : b), series[0] ?? { t: 0, calls: 0, failures: 0 })

  // what needs a decision or a fix, most urgent first
  const items: Array<{ key: string; icon: Parameters<typeof Icon>[0]['icon']; title: string; sub: string; to: string; action: string }> = []
  const pending = s.pairing.sessions.filter((x) => !x.done && !x.rejected && !x.confirmed)
  if (pending.length) items.push({ key: 'pair', icon: 'device.card', title: `${pending.length} 个配对请求等待确认`, sub: T['cards.pairing_request'], to: 'cards', action: '查看' })
  if (cards.data?.pairing.localNetwork && !cards.data.pairing.localNetwork.ok) {
    items.push({ key: 'lan', icon: 'lan', title: T['cards.local_network_title'], sub: T['overview.item_lan'], to: 'cards', action: '查看' })
  }
  if (!s.node.running) items.push({ key: 'node', icon: 'nav.node', title: 'ANet 节点未运行', sub: s.node.message || T['overview.item_node'], to: 'diagnostics.status', action: '查看' })
  if (s.sync.error) items.push({ key: 'sync', icon: 'sync', title: '服务设置未能写入节点', sub: s.sync.error, to: 'diagnostics.status', action: '查看' })
  if (!s.gateway.listening) items.push({ key: 'gw', icon: 'lan', title: '卡片网关未在监听', sub: s.gateway.error || '端口不可用', to: 'diagnostics.status', action: '查看' })
  for (const x of s.services.filter((v) => v.enabled && !v.ready)) {
    items.push({ key: `svc-${x.key}`, icon: SERVICE_ICON[x.key] ?? 'service', title: `${x.title}尚未就绪`, sub: x.note || T['overview.item_engine'], to: ['mlx', 'minimax', 'openai'].includes(x.engine) ? 'models' : 'services', action: '设置' })
  }

  return (
    <>
      <Readouts>
        <Readout
          label={<><StatusGlyph tone={node.tone} />ANet 节点</>}
          value={node.word}
          sub={s.node.running ? hubWord(s.node.hubState) : s.node.message || '节点未运行'}
          onClick={() => go('diagnostics.status')}
        />
        <Readout
          label={<><StatusGlyph tone={s.gateway.listening ? 'on' : 'error'} />卡片网关</>}
          value={s.gateway.listening ? '监听中' : '未监听'}
          sub={<span className="num">{s.gateway.addresses[0] ? `${s.gateway.addresses[0]}:${s.gateway.port}` : `端口 ${s.gateway.port}`}</span>}
          onClick={() => go('diagnostics.status')}
        />
        <Readout
          label={<><StatusGlyph tone={online.length ? 'on' : 'off'} />ANet Card</>}
          value={<span className="tnum">{online.length} / {s.cards.length} 在线</span>}
          sub={online.length ? `在线：${online.map((c) => c.name || c.id).join('、')}` : s.cards.length ? '当前没有在线的卡片' : '尚未配对卡片'}
          onClick={() => go('cards')}
        />
        <Readout
          label={<><StatusGlyph tone={llm.tone} />本机大模型</>}
          value={llm.word}
          sub={s.llm.state === 'absent' ? '尚未安装' : s.llm.model.title}
          onClick={() => go('models')}
        />
      </Readouts>

      <Section
        title="最近 24 小时"
        description={totals.calls ? `${int(totals.calls)} 次调用，失败 ${int(totals.failures)} 次（${pct(totals.failures, totals.calls)}），平均耗时 ${ms(totals.avgMs)}。` : '最近 24 小时没有调用。'}
        action={
          <Button variant="ghost" size="sm" onClick={() => go('diagnostics.usage')}>
            详细用量
            <Icon icon="chevron.right" data-icon="inline-end" />
          </Button>
        }
      >
        <ChartFrame title="" source={`每点 = 1 小时 · 峰值 ${int(peak.calls)} 次，在 ${clock(peak.t)} · 数据来源：本机调用记录`} className="gap-1">
          <HairlineLine
            points={series.map((p) => ({ v: p.calls, tip: `${clock(p.t)} 起 1 小时 · ${int(p.calls)} 次${p.failures ? ` · 失败 ${p.failures} 次` : ''}` }))}
            height={156}
            valueLabel={(v) => int(v)}
            xLabels={series.length > 1 ? [[0, clock(series[0].t)], [Math.floor(series.length / 2), clock(series[Math.floor(series.length / 2)].t)], [series.length - 1, '现在']] : []}
            ariaLabel="最近 24 小时每小时调用次数"
          />
        </ChartFrame>
      </Section>

      <Section title="待处理事项" description={items.length ? `${items.length} 项需要处理。` : undefined} flush={items.length > 0}>
        {items.length ? (
          <Rows>
            {items.map((it) => (
              <Row key={it.key} icon={<Icon icon={it.icon} className="size-4" />} title={it.title} sub={it.sub}>
                <Button variant="outline" size="sm" onClick={() => go(it.to)}>
                  {it.action}
                </Button>
              </Row>
            ))}
          </Rows>
        ) : (
          <span className="flex items-center gap-2 text-ed-value text-muted-foreground">
            <StatusWord tone="on" word="正常" />
            {T['overview.attention_none']}
          </span>
        )}
      </Section>
    </>
  )
}
