// Class merging for the app and the shadcn sources (relay lib/utils.ts). Every key added in an @theme block of styles/**
// is registered here, otherwise `text-hud-sub` would be taken for a text colour and swallow `text-muted-foreground`.
import { createCn } from 'cn/config'

export const CN_THEME = {
  text: ['hud-kpi', 'hud-title', 'hud-sub', 'hud-cap', 'ed-title', 'ed-value'],
  ease: ['smooth-out', 'in-out', 'out', 'bounce'],
  blur: ['small', 'medium'],
  shadow: ['pop', 'sm', 'md', 'lg', 'xl'],
  font: ['sans', 'mono', 'heading'],
} as const

export const CN_DURATIONS = ['stagger', 'micro', 'quick', 'fast', 'medium', 'slow'] as const

export const cn = createCn({
  extend: {
    theme: {
      text: [...CN_THEME.text],
      ease: [...CN_THEME.ease],
      blur: [...CN_THEME.blur],
      shadow: [...CN_THEME.shadow],
      font: [...CN_THEME.font],
    },
    classGroups: {
      duration: [{ duration: [...CN_DURATIONS] }],
    },
  },
})
