// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import {cn} from '@/lib/utils';

/**
 * Arcade push-button, front view — two concentric circles like the Figma
 * mock: a dark bezel underneath and a smaller, lighter plunger on top,
 * with inner/drop shadows doing the depth. Pressing visually sinks the
 * plunger into the bezel.
 *
 * Purely presentational: press logic comes through onPressStart/onPressEnd
 * (pointer events, so mouse + touch behave the same).
 */

type ArcadeColor = 'violet' | 'bone' | 'red' | 'amber' | 'yellow' | 'sky' | 'green';

const PALETTES: Record<ArcadeColor, {
    bezel: string;
    plunger: string;
    plungerPressed: string;
    rim: string;
    label: string;
}> = {
    // Figma reference: plunger #9570D8, ring #765BB8
    violet: {
        bezel: 'radial-gradient(circle at 50% 40%, #5d4694 60%, #443268 100%)',
        plunger: 'radial-gradient(circle at 42% 32%, #9570d8 55%, #7551b5 100%)',
        plungerPressed: 'radial-gradient(circle at 42% 38%, #8260c4 55%, #64459e 100%)',
        rim: 'rgba(255,255,255,0.18)',
        label: '#f5f0ff',
    },
    bone: {
        bezel: 'radial-gradient(circle at 50% 40%, #292524 60%, #1c1917 100%)',
        plunger: 'radial-gradient(circle at 42% 32%, #d6d3d1 55%, #a8a29e 100%)',
        plungerPressed: 'radial-gradient(circle at 42% 38%, #c7c2bd 55%, #8f8881 100%)',
        rim: 'rgba(255,255,255,0.16)',
        label: '#1c1917',
    },
    red: {
        bezel: 'radial-gradient(circle at 50% 40%, #2d0707 60%, #1c0505 100%)',
        plunger: 'radial-gradient(circle at 42% 32%, #dc2626 55%, #991b1b 100%)',
        plungerPressed: 'radial-gradient(circle at 42% 38%, #b91c1c 55%, #7f1d1d 100%)',
        rim: 'rgba(255,255,255,0.12)',
        label: '#fff5f5',
    },
    amber: {
        bezel: 'radial-gradient(circle at 50% 40%, #2d1102 60%, #1c0a02 100%)',
        plunger: 'radial-gradient(circle at 42% 32%, #f59e0b 55%, #b45309 100%)',
        plungerPressed: 'radial-gradient(circle at 42% 38%, #d97706 55%, #92400e 100%)',
        rim: 'rgba(255,255,255,0.12)',
        label: '#1c0a02',
    },
    // The siren's TONE button: the Siren-1 VST faceplate's yellow (#e8d23c).
    yellow: {
        bezel: 'radial-gradient(circle at 50% 40%, #2b2604 60%, #1b1803 100%)',
        plunger: 'radial-gradient(circle at 42% 32%, #e8d23c 55%, #b39f1c 100%)',
        plungerPressed: 'radial-gradient(circle at 42% 38%, #cbb62a 55%, #8f7f14 100%)',
        rim: 'rgba(255,255,255,0.12)',
        label: '#1f1b02',
    },
    sky: {
        bezel: 'radial-gradient(circle at 50% 40%, #062338 60%, #041826 100%)',
        plunger: 'radial-gradient(circle at 42% 32%, #0ea5e9 55%, #0369a1 100%)',
        plungerPressed: 'radial-gradient(circle at 42% 38%, #0284c7 55%, #075985 100%)',
        rim: 'rgba(255,255,255,0.12)',
        label: '#06283d',
    },
    green: {
        bezel: 'radial-gradient(circle at 50% 40%, #05291a 60%, #03190f 100%)',
        plunger: 'radial-gradient(circle at 42% 32%, #22c55e 55%, #15803d 100%)',
        plungerPressed: 'radial-gradient(circle at 42% 38%, #16a34a 55%, #166534 100%)',
        rim: 'rgba(255,255,255,0.12)',
        label: '#04210f',
    },
};

export function ArcadeButton({
                                 label,
                                 color = 'violet',
                                 className,
                                 active = false,
                                 onPressStart,
                                 onPressEnd,
                             }: {
    label: React.ReactNode;
    color?: ArcadeColor;
    /** Size the button via className (e.g. "w-14 h-14 lg:w-20 lg:h-20"). */
    className?: string;
    /** Controlled latched state: keeps the plunger sunk while engaged. */
    active?: boolean;
    onPressStart?: () => void;
    onPressEnd?: () => void;
}) {
    const [pressedRaw, setPressed] = React.useState(false);
    const pressed = pressedRaw || active;
    const p = PALETTES[color];

    const down = (e: React.PointerEvent) => {
        e.preventDefault();
        (e.target as Element).setPointerCapture(e.pointerId);
        setPressed(true);
        onPressStart?.();
    };
    const up = () => {
        if (!pressedRaw) return;
        setPressed(false);
        onPressEnd?.();
    };

    return (
        <button
            type="button"
            className={cn('relative rounded-full select-none outline-none', className)}
            style={{
                background: p.bezel,
                // front view: drop shadows black, inner shadows white
                boxShadow: [
                    '0 6px 14px rgba(0,0,0,0.55)',            // drop (black)
                    '0 2px 4px rgba(0,0,0,0.5)',              // drop (black)
                    'inset 0 2px 3px rgba(255,255,255,0.14)', // inner (white)
                ].join(', '),
                touchAction: 'none',
                WebkitTapHighlightColor: 'transparent',
            }}
            onPointerDown={down}
            onPointerUp={up}
            onPointerLeave={up}
            onPointerCancel={up}
            onContextMenu={(e) => e.preventDefault()}
        >
            {/* plunger — stays in place (front view); the press reads through
                shadows and shading only */}
            <span
                className="absolute rounded-full flex items-center justify-center font-bold transition-all duration-[70ms] ease-out"
                style={{
                    inset: '11%',
                    background: pressed ? p.plungerPressed : p.plunger,
                    border: `1px solid ${p.rim}`,
                    color: p.label,
                    boxShadow: pressed
                        ? [
                            '0 1px 3px rgba(0,0,0,0.45)',             // drop (black), almost flush
                            'inset 0 1px 3px rgba(255,255,255,0.18)', // inner (white), dimmed
                        ].join(', ')
                        : [
                            '0 5px 10px rgba(0,0,0,0.55)',            // drop (black), raised
                            'inset 0 3px 6px rgba(255,255,255,0.38)', // inner (white), glossy
                        ].join(', '),
                    textShadow: '0 1px 1px rgba(255,255,255,0.25), 0 -1px 1px rgba(0,0,0,0.3)',
                }}
            >
                {label}
            </span>
        </button>
    );
}
