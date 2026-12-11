// ANet Local icon registry (brief icons.ts, extended). Geometry: lucide@1.48.0 IconNode data (ISC), rendered and
// morphed by morphicons@2.0.2 (MIT) through anet-relay's Icon / StateIcon pattern. Business code uses semantic keys
// only; lucide-react is never imported. PARTNERS holds the alternate geometry for <StateIcon icon={key} alt>.
import {
  Activity, ArrowDown, ArrowUp, AudioLines, AudioWaveform, BookUser, BrainCircuit, ChartLine, Check, ChevronDown, ChevronRight,
  ChevronUp, CircleAlert, CircleCheck, CircleQuestionMark, Clock, Cloud, CloudOff, Copy, Database, Ellipsis, Eye, EyeOff,
  FileAudio, FlaskConical, FolderOpen, Globe, HardDrive, ImageUp, Info, KeyRound, LayoutGrid, Link, ListChecks, ListTodo,
  LoaderCircle, Lock, MessageSquareText, MessagesSquare, Mic, Microchip, Minus, Network, Pencil, Play, Plus, Power,
  RefreshCw, RotateCcw, RotateCw, ScanEye, Search, SendHorizontal, Server, ServerOff, Settings, Square, Stethoscope, Target, Terminal,
  TriangleAlert, Trash, Unlink, Users, Volume2, Waypoints, Wifi, X, Bot, Inbox, ShieldAlert, Smartphone, QrCode,
} from 'lucide'
import type { IconNode } from './types'

export const ICONS = {
  // brief §6
  'net.online': Cloud,            // alt: CloudOff
  'device.card': Microchip,       // ANet Card hardware (open decision 5: Microchip)
  'device.phone': Smartphone,     // a phone paired with a pairing offer (0.2.1)
  'qr': QrCode,
  'service': Server,              // alt: ServerOff
  'svc.llm': BrainCircuit,
  'svc.storage': HardDrive,
  'svc.memory': Database,
  'svc.recording': AudioLines,    // open decision 5: AudioLines
  'svc.intent': Target,           // open decision 5: Target
  'model.state': Activity,        // alt: Minus (the running pulse flattens when stopped)
  'model.toggle': Play,           // alt: Square
  'model.starting': LoaderCircle, // rotation only (shadcn Spinner), never a morph target
  'share.scope': Lock,            // one slot morphs Lock -> Users -> Globe (SCOPES)
  'settings': Settings,
  'usage': ChartLine,
  'add': Plus,                    // alt: X
  'remove': Trash,
  'key': KeyRound,
  'link': Link,                   // alt: Unlink
  'warning': TriangleAlert,
  'error': CircleAlert,
  'check': Check,
  'success': CircleCheck,
  'copy': Copy,                   // alt: Check
  'chevron.down': ChevronDown,    // alt: ChevronUp
  'info': Info,
  // services (one glyph each; the brief's svc.* keys plus the remaining capabilities)
  'svc.chat': MessageSquareText,
  'svc.summarize': ListChecks,
  'svc.vision': ScanEye,
  'svc.asr': Mic,
  'svc.tts': Volume2,
  'svc.embed': Waypoints,
  'svc.voice': AudioWaveform,
  // navigation and actions
  'nav.overview': LayoutGrid,
  'nav.sharing': Users,
  'nav.node': Network,
  'nav.contacts': BookUser,
  'nav.messages': MessagesSquare,
  'nav.tasks': ListTodo,
  'nav.diagnostics': Stethoscope,
  'chevron.right': ChevronRight,
  'scope.mine': Lock,
  'scope.people': Users,
  'scope.public': Globe,
  'reveal': FolderOpen,
  'sync': RefreshCw,
  'restart': RotateCw,
  'rename': Pencil,
  'more': Ellipsis,
  'quit': Power,
  'search': Search,
  'send': SendHorizontal,
  'time': Clock,
  'eye': Eye,                     // alt: EyeOff
  'lan': Wifi,
  'console': Terminal,
  'try': FlaskConical,
  'file.audio': FileAudio,
  'file.image': ImageUp,
  'close': X,
  'help': CircleQuestionMark,
  'move.up': ArrowUp,
  'move.down': ArrowDown,
  'reset': RotateCcw,
  'audio.play': Play,             // alt: Square (play / stop of an archived voice message)
  'agent': Bot,                   // an agent (Claude Code and others) through the ANet Inbox
  'inbox': Inbox,
  'risk.high': ShieldAlert,
} as const satisfies Record<string, IconNode>

export type IconKey = keyof typeof ICONS

export const PARTNERS: Partial<Record<IconKey, IconNode>> = {
  'net.online': CloudOff,
  'service': ServerOff,
  'model.state': Minus,
  'model.toggle': Square,
  'add': X,
  'link': Unlink,
  'copy': Check,
  'chevron.down': ChevronUp,
  'eye': EyeOff,
  'audio.play': Square,
}

/** Three-state sharing scope: one StateIcon slot morphs between these (snappy, user action). */
export const SCOPES = { mine: Lock, people: Users, public: Globe } as const satisfies Record<string, IconNode>
