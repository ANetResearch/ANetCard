// 诊断: the running details, for troubleshooting and checks, in four tabs. 运行状态: the ANet node (start, stop,
// restart, sync; identity and hub), the card gateway and the synchronisation of the service settings into the node.
// 用量: calls by time, service, caller and capability, and the most recent calls (Usage.tsx). 访问策略: the node's
// inbound policy as ANet Local wrote it, read only. 文件位置: programs, data and logs.
import * as React from 'react'
import { mutate, useQuery } from '@/api/store'
import type { CardsInfo, NodeInfo, Settings, Status } from '@/api/types'
import { CAPABILITY_SERVICE, DIAG_TABS, SERVICE_TITLE, hubConnected, hubConnecting, hubWord, nodeState, type DiagTab } from '@/copy'
import { T } from '@/text'
import { ago, shortAid, stamp } from '@/lib/format'
import { Alert, AlertDescription, AlertTitle } from '@/ui/components/ui/alert'
import { Badge } from '@/ui/components/ui/badge'
import { Button } from '@/ui/components/ui/button'
import { Spinner } from '@/ui/components/ui/spinner'
import { Table, TableBody, TableCell, TableHead, TableHeader, TableRow } from '@/ui/components/ui/table'
import { useAction, useNow, notify } from '@/ui/common/hooks'
import { CopyButton, PathRow, Section, Value } from '@/ui/common/parts'
import { StatusWord } from '@/ui/common/status'
import { Icon, StateIcon } from '@/ui/icons'
import type { PageProps } from '../Settings'
import { Facts, Loaded, PageIntro, Segmented } from '../shared'
import { UsageBody } from './Usage'

export function DiagnosticsPage({ tab, setTab }: PageProps) {
  const current: DiagTab = DIAG_TABS.some((t) => t.id === tab) ? (tab as DiagTab) : 'status'
  return (
    <>
      <PageIntro text={T['diagnostics.intro']}>
        <Segmented value={current} options={DIAG_TABS} onChange={setTab} label="诊断内容" />
      </PageIntro>
      {current === 'status' ? <StatusTab /> : current === 'usage' ? <UsageBody /> : current === 'policy' ? <PolicyTab /> : <PathsTab />}
    </>
  )
}

// ---- 运行状态 ----
function StatusTab() {
  const q = useQuery<NodeInfo>('/api/node', 10000)
  const cards = useQuery<CardsInfo>('/api/cards', 10000)
  const status = useQuery<Status>('/api/status')
  return (
    <Loaded q={q}>
      {(n) => (
        <>
          <NodeSection n={n} />
          {cards.data ? <GatewaySection c={cards.data} /> : null}
          <SyncSection n={n} socket={status.data?.capabilitySocket} />
        </>
      )}
    </Loaded>
  )
}

function NodeSection({ n }: { n: NodeInfo }) {
  const st = n.status
  const state = nodeState(st)
  const [run, pending] = useAction(async (action: 'start' | 'stop' | 'restart' | 'sync') => {
    await mutate(`/api/node/${action}`, {}, '/api/node')
    if (action === 'sync') notify('同步完成', '服务与共享设置已写入节点。')
  })
  const [last, setLast] = React.useState<string | null>(null)
  const act = (a: 'start' | 'stop' | 'restart' | 'sync') => {
    setLast(a)
    void run(a)
  }
  const busy = (a: string) => pending && last === a
  return (
    <Section
      title="ANet 节点"
      description={T['diagnostics.node_desc']}
      action={<StatusWord tone={state.tone} word={state.word} reason={st.message || undefined} />}
      flush
    >
      <div className="flex flex-wrap items-center gap-2 px-5 pt-4 pb-1">
        {st.running ? (
          <>
            <Button variant="outline" disabled={pending} onClick={() => act('restart')}>
              {busy('restart') ? <Spinner data-icon="inline-start" /> : <Icon icon="restart" data-icon="inline-start" />}
              重启节点
            </Button>
            <Button variant="outline" disabled={pending} onClick={() => act('stop')}>
              <StateIcon icon="model.toggle" alt data-icon="inline-start" />
              停止节点
            </Button>
          </>
        ) : (
          <Button disabled={pending} onClick={() => act('start')}>
            {busy('start') ? <Spinner data-icon="inline-start" /> : <StateIcon icon="model.toggle" data-icon="inline-start" />}
            启动节点
          </Button>
        )}
        <span className="ml-2 text-hud-sub text-muted-foreground">{T['diagnostics.node_stop_hint']}</span>
      </div>
      {!st.running && st.message ? (
        <div className="px-5 pt-3">
          <Alert>
            <Icon icon="warning" />
            <AlertTitle>节点报告</AlertTitle>
            <AlertDescription className="num text-[11px] whitespace-pre-wrap">{st.message}</AlertDescription>
          </Alert>
        </div>
      ) : null}
      <div className="pt-3">
        <Facts
          rows={[
            ['名称', <Value value={st.name} reason="节点尚未设置名称" mono={false} />],
            [
              'AID',
              st.aid ? (
                <>
                  <span className="num min-w-0 truncate" data-selectable="" title={st.aid}>
                    {st.aid}
                  </span>
                  <CopyButton text={st.aid} label="复制 AID" size="icon-xs" />
                </>
              ) : (
                <Value value={null} reason="节点未运行，无法读取身份" />
              ),
            ],
            ['枢纽', <Value value={st.hub} reason="节点未配置枢纽" />],
            ['枢纽连接', <StatusWord tone={hubConnected(st.hubState) ? 'on' : hubConnecting(st.hubState) ? 'busy' : 'off'} word={hubWord(st.hubState)} />],
            ['节点版本', <Value value={st.version} reason="节点未运行" />],
            st.running && st.message ? ['节点消息', <span className="text-muted-foreground">{st.message}</span>] : null,
          ]}
        />
      </div>
    </Section>
  )
}

function GatewaySection({ c }: { c: CardsInfo }) {
  const ln = c.pairing.localNetwork
  return (
    <Section title="卡片网关" description={T['diagnostics.gateway_desc']} flush>
      <Facts
        rows={[
          [
            '地址',
            <>
              <span className="num" data-selectable="">
                {c.url}
              </span>
              <CopyButton text={c.url} label="复制地址" size="icon-xs" />
            </>,
          ],
          ['端口', <span className="num">{c.port}</span>],
          ['局域网地址', <span className="num">{c.addresses.join(' · ') || '—'}</span>],
          ln ? ['本地网络权限', <StatusWord tone={ln.ok ? 'on' : 'error'} word={ln.ok ? '已允许' : '未允许'} reason={ln.ok ? undefined : T['cards.local_network_body']} />] : null,
        ]}
      />
    </Section>
  )
}

function SyncSection({ n, socket }: { n: NodeInfo; socket?: { ok: boolean; error: string } }) {
  const now = useNow(5000)
  const [sync, syncing] = useAction(async () => {
    await mutate('/api/node/sync', {}, '/api/node')
    notify('同步完成', '服务与共享设置已写入节点。')
  })
  return (
    <Section
      title="同步"
      description={T['diagnostics.sync_desc']}
      action={
        <Button variant="outline" size="sm" disabled={syncing} onClick={() => void sync()}>
          {syncing ? <Spinner data-icon="inline-start" /> : <Icon icon="sync" data-icon="inline-start" />}
          立即同步
        </Button>
      }
      flush
    >
      {n.sync.error ? (
        <div className="px-5 pt-4">
          <Alert>
            <Icon icon="warning" />
            <AlertTitle>上次同步未完成</AlertTitle>
            <AlertDescription>{n.sync.error}</AlertDescription>
          </Alert>
        </div>
      ) : null}
      <Facts
        rows={[
          ['上次同步', n.sync.at ? <span>{stamp(n.sync.at)}<span className="ml-2 text-muted-foreground">{ago(n.sync.at, now)}</span></span> : <span className="text-muted-foreground">尚未同步</span>],
          ['结果', <StatusWord tone={n.sync.error ? 'error' : n.sync.at ? 'on' : 'idle'} word={n.sync.error ? '异常' : n.sync.at ? '成功' : '尚未同步'} />],
          socket
            ? ['能力接口', <StatusWord tone={socket.ok ? 'on' : 'error'} word={socket.ok ? '正常' : '异常'} reason={socket.ok ? T['diagnostics.socket_ok'] : socket.error} />]
            : null,
        ]}
      />
    </Section>
  )
}

// ---- 访问策略 ----
function PolicyTab() {
  const q = useQuery<NodeInfo>('/api/node', 10000)
  return <Loaded q={q}>{(n) => <Policy n={n} />}</Loaded>
}

function Policy({ n }: { n: NodeInfo }) {
  const list = (items: string[], empty: string) =>
    items.length ? (
      <span className="flex min-w-0 flex-col gap-0.5">
        {items.map((a) => (
          <span key={a} className="flex items-center gap-1">
            <span className="num truncate text-[11px]" title={a} data-selectable="">
              {a}
            </span>
            <CopyButton text={a} label="复制 AID" size="icon-xs" />
          </span>
        ))}
      </span>
    ) : (
      <span className="text-muted-foreground">{empty}</span>
    )
  return (
    <>
      <Section title="入站策略" description={T['diagnostics.policy_desc']} flush>
        <Facts
          labelWidth="w-28"
          rows={[
            ['入站策略', <span className="num">{n.policy || '—'}</span>],
            ['允许的用户', list(n.allow, '无')],
            ['信任的用户', list(n.trust, '无')],
            ['本机管理的用户', list(n.managedPeers, '无')],
          ]}
        />
      </Section>
      <Section title="向所有人公开的能力" flush={n.publicCapabilities.length > 0}>
        {n.publicCapabilities.length === 0 ? (
          <span className="text-ed-value text-muted-foreground">没有公开的能力。</span>
        ) : (
          <div data-lf-table="" className="px-5 pt-1 pb-2">
            <Table>
              <TableHeader>
                <TableRow>
                  <TableHead className="h-9 px-0 text-[11px]">能力</TableHead>
                  <TableHead className="h-9 text-[11px]">服务</TableHead>
                  <TableHead className="h-9 text-[11px]">限定用户</TableHead>
                </TableRow>
              </TableHeader>
              <TableBody>
                {n.publicCapabilities.map((c) => (
                  <TableRow key={c.id}>
                    <TableCell className="num px-0 py-2 text-ed-value">{c.id}</TableCell>
                    <TableCell className="py-2 text-ed-value">{SERVICE_TITLE[CAPABILITY_SERVICE[c.id] ?? ''] ?? '—'}</TableCell>
                    <TableCell className="py-2 text-ed-value">
                      {Array.isArray(c.allow_only) && c.allow_only.length ? (
                        <span className="flex flex-wrap gap-1">
                          {c.allow_only.map((a) => (
                            <Badge key={a} variant="outline" className="num font-normal">
                              {shortAid(a)}
                            </Badge>
                          ))}
                        </span>
                      ) : (
                        <span className="text-muted-foreground">不限</span>
                      )}
                    </TableCell>
                  </TableRow>
                ))}
              </TableBody>
            </Table>
          </div>
        )}
      </Section>
    </>
  )
}

// ---- 文件位置 ----
function PathsTab() {
  const q = useQuery<NodeInfo>('/api/node', 10000)
  const settings = useQuery<Settings>('/api/settings', 0)
  return (
    <Loaded q={q}>
      {(n) => (
        <Section title="文件位置" description={T['diagnostics.paths_desc']} flush>
          <Facts
            rows={[
              ['anet 程序', <PathRow path={n.binary} />],
              ['节点数据', <PathRow path={n.dataDir} />],
              ['能力接口', <PathRow path={n.socket} reveal={false} />],
              settings.data ? ['ANet Local 数据', <PathRow path={settings.data.dataDir} />] : null,
              settings.data ? ['日志', <PathRow path={settings.data.log} />] : null,
            ]}
          />
        </Section>
      )}
    </Loaded>
  )
}
