// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {useId} from 'react';
import {mapFrom01Linear} from '@dsp-ts/math';

type KnobBaseThumbProps = {
  readonly theme: 'stone' | 'pink' | 'green' | 'sky';
  readonly value01: number;
  /** Where the physical pot really is, drawn when it differs from the value. */
  readonly ghost01?: number | null;
};

const ACCENTS: Record<KnobBaseThumbProps['theme'], {color: string; glow: string}> = {
  stone: {color: '#e7e5e4', glow: 'rgba(231,229,228,0.35)'},
  pink: {color: '#f472b6', glow: 'rgba(244,114,182,0.45)'},
  green: {color: '#4ade80', glow: 'rgba(74,222,128,0.45)'},
  sky: {color: '#38bdf8', glow: 'rgba(56,189,248,0.45)'},
};

const ANGLE_MIN = -145;
const ANGLE_MAX = 145;
const C = 32; // center
const R_ARC = 29; // value arc radius
const R_BODY = 23; // knob body radius

const pol = (deg: number, r: number): [number, number] => {
  const rad = (deg * Math.PI) / 180;
  return [C + r * Math.sin(rad), C - r * Math.cos(rad)];
};

const arcPath = (from: number, to: number, r: number): string => {
  const [x0, y0] = pol(from, r);
  const [x1, y1] = pol(to, r);
  return `M ${x0.toFixed(2)} ${y0.toFixed(2)} A ${r} ${r} 0 ${to - from > 180 ? 1 : 0} 1 ${x1.toFixed(2)} ${y1.toFixed(2)}`;
};

export function KnobBaseThumb({theme, value01, ghost01 = null}: KnobBaseThumbProps) {
  const angle = mapFrom01Linear(value01, ANGLE_MIN, ANGLE_MAX);
  const {color, glow} = ACCENTS[theme];
  const uid = useId().replace(/:/g, '');

  const [tipX, tipY] = pol(angle, R_BODY - 4);
  const [baseX, baseY] = pol(angle, 9);
  const ghostAngle = ghost01 === null ? null : mapFrom01Linear(ghost01, ANGLE_MIN, ANGLE_MAX);

  return (
    <svg viewBox="0 0 64 64" className="absolute h-full w-full" aria-hidden>
      <defs>
        {/* off-center light on a dark metal body */}
        <radialGradient id={`body-${uid}`} cx="38%" cy="30%" r="75%">
          <stop offset="0%" stopColor="#52525b"/>
          <stop offset="55%" stopColor="#27272a"/>
          <stop offset="100%" stopColor="#101013"/>
        </radialGradient>
        <linearGradient id={`rim-${uid}`} x1="0" y1="0" x2="0" y2="1">
          <stop offset="0%" stopColor="rgba(255,255,255,0.35)"/>
          <stop offset="40%" stopColor="rgba(255,255,255,0.06)"/>
          <stop offset="100%" stopColor="rgba(0,0,0,0.7)"/>
        </linearGradient>
      </defs>

      {/* track + value arcs */}
      <path d={arcPath(ANGLE_MIN, ANGLE_MAX, R_ARC)} fill="none"
            stroke="rgba(255,255,255,0.10)" strokeWidth={2.5} strokeLinecap="round"/>
      {angle > ANGLE_MIN + 0.5 && (
        <path d={arcPath(ANGLE_MIN, angle, R_ARC)} fill="none"
              stroke={color} strokeWidth={2.5} strokeLinecap="round"
              style={{filter: `drop-shadow(0 0 3px ${glow})`}}/>
      )}

      {/* ghost needle: where the pot is. Neutral and outside the body, so it never reads as the value. */}
      {ghostAngle !== null && (
        <line x1={pol(ghostAngle, R_BODY + 1)[0]} y1={pol(ghostAngle, R_BODY + 1)[1]}
              x2={pol(ghostAngle, R_ARC + 3)[0]} y2={pol(ghostAngle, R_ARC + 3)[1]}
              stroke="#fff" strokeWidth={1.8} strokeLinecap="round" opacity={0.8}/>
      )}

      {/* drop shadow under the body */}
      <circle cx={C} cy={C + 1.5} r={R_BODY} fill="rgba(0,0,0,0.55)"/>
      {/* body + rim */}
      <circle cx={C} cy={C} r={R_BODY} fill={`url(#body-${uid})`}/>
      <circle cx={C} cy={C} r={R_BODY} fill="none" stroke={`url(#rim-${uid})`} strokeWidth={1.4}/>

      {/* pointer */}
      <line x1={baseX} y1={baseY} x2={tipX} y2={tipY}
            stroke={color} strokeWidth={2.6} strokeLinecap="round"
            style={{filter: `drop-shadow(0 0 3px ${glow})`}}/>
      <circle cx={tipX} cy={tipY} r={1.4} fill="#fff" opacity={0.9}/>
    </svg>
  );
}
