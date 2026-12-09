import React from 'react'
import { Composition } from 'remotion'
import { END_SECONDS, EndCard, QNX_SECONDS, QnxArch, RESULTS_SECONDS, Results } from './Plastica'
import { fontCss } from './theme'

const FPS = 60
const withFonts = (C: React.FC): React.FC => () => (
  <>
    <style>{fontCss}</style>
    <C />
  </>
)
const comp = (id: string, C: React.FC, seconds: number) => (
  <Composition id={id} component={withFonts(C)} durationInFrames={Math.round(seconds * FPS)} fps={FPS} width={1920} height={1080} />
)

export const Root: React.FC = () => (
  <>
    {comp('results', Results, RESULTS_SECONDS)}
    {comp('qnx-arch', QnxArch, QNX_SECONDS)}
    {comp('end-card', EndCard, END_SECONDS)}
  </>
)
