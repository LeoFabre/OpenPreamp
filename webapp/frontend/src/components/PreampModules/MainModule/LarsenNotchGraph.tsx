// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import clsx from 'clsx';
import {useSettingsStore} from '@/stores/settingsStore';
import {
    formatLarsenHz,
    LARSEN_NOTCH_COUNT,
    useLarsenPoolView,
} from '@/components/PreampModules/MainModule/larsenMeters.ts';

const F_MIN = 120;
const F_MAX = 10000;
const DB_MIN = -36;
const DB_MAX = 0;
const TICKS = [150, 300, 700, 1000, 3000, 7000, 10000];

export type LarsenGraphChannel = {
    label: string;
    slot: number;
    enabled: boolean;
    color: string;
};

const xOf = (hz: number) => Math.log(hz / F_MIN) / Math.log(F_MAX / F_MIN);
const yOf = (db: number) => (DB_MAX - Math.max(DB_MIN, Math.min(DB_MAX, db))) / (DB_MAX - DB_MIN);

function notchPath(x: number, y: number, width: number, height: number): string {
    const px = x * width;
    const py = 18 + y * (height - 42);
    const spread = 22;
    const baseY = 18;
    return [
        `M ${Math.max(0, px - spread * 2).toFixed(1)} ${baseY}`,
        `C ${(px - spread).toFixed(1)} ${baseY}, ${(px - spread * 0.55).toFixed(1)} ${py.toFixed(1)}, ${px.toFixed(1)} ${py.toFixed(1)}`,
        `C ${(px + spread * 0.55).toFixed(1)} ${py.toFixed(1)}, ${(px + spread).toFixed(1)} ${baseY}, ${Math.min(width, px + spread * 2).toFixed(1)} ${baseY}`,
    ].join(' ');
}

function LarsenGraphChannelLayer({channel, width, height}: {
    channel: LarsenGraphChannel;
    width: number;
    height: number;
}) {
    const view = useLarsenPoolView(channel.slot);
    const metersOn = useSettingsStore((s) => s.metersEnabled);
    const active = metersOn && channel.enabled && view.fresh;

    return (
        <g opacity={active ? 1 : 0.28}>
            {view.notches.map((n, i) => {
                if (!active || n.hz <= 0) return null;
                const x = xOf(Math.max(F_MIN, Math.min(F_MAX, n.hz)));
                const y = yOf(n.db);
                const px = x * width;
                const py = 18 + y * (height - 42);
                return (
                    <g key={`${channel.label}-${i}`}>
                        <path
                            d={notchPath(x, y, width, height)}
                            fill="none"
                            stroke={channel.color}
                            strokeLinecap="round"
                            strokeWidth={2}
                        />
                        <circle cx={px} cy={py} r={3.5} fill={channel.color}/>
                    </g>
                );
            })}
        </g>
    );
}

function GraphLegend({channel}: {channel: LarsenGraphChannel}) {
    const view = useLarsenPoolView(channel.slot);
    const metersOn = useSettingsStore((s) => s.metersEnabled);
    const activeNotches = metersOn && channel.enabled && view.fresh
        ? view.notches.filter((n) => n.hz > 0)
        : [];
    const label = activeNotches.length > 0
        ? `${activeNotches.length}/${LARSEN_NOTCH_COUNT} ${formatLarsenHz(activeNotches[0].hz)}`
        : channel.enabled ? 'listening' : 'off';

    return (
        <div className={clsx('flex min-w-0 items-center gap-2', !channel.enabled && 'opacity-50')}>
            <span className="h-2.5 w-2.5 shrink-0 rounded-full" style={{backgroundColor: channel.color}}/>
            <span className="shrink-0 font-medium">{channel.label}</span>
            <span className="min-w-0 truncate tabular-nums text-foreground/55">{label}</span>
        </div>
    );
}

export function LarsenNotchGraph({channels}: {channels: LarsenGraphChannel[]}) {
    const ref = React.useRef<HTMLDivElement>(null);
    const [width, setWidth] = React.useState(0);
    const height = 176;
    const plotBottom = height - 24;

    React.useLayoutEffect(() => {
        const el = ref.current;
        if (!el) return;
        const ro = new ResizeObserver(() => setWidth(el.clientWidth));
        ro.observe(el);
        setWidth(el.clientWidth);
        return () => ro.disconnect();
    }, []);

    return (
        <div className="flex flex-col gap-2">
            <div
                ref={ref}
                className="relative h-44 w-full min-w-[18rem] overflow-hidden rounded-md border border-border/60 bg-black/30"
            >
                {width > 0 && (
                    <svg width={width} height={height} className="absolute inset-0">
                        <rect x={0} y={0} width={width} height={height} fill="transparent"/>
                        {TICKS.map((hz) => {
                            const x = xOf(hz) * width;
                            return (
                                <g key={hz}>
                                    <line x1={x} x2={x} y1={12} y2={plotBottom}
                                          stroke="currentColor" className="text-foreground/10"/>
                                    <text x={x} y={height - 8} textAnchor="middle"
                                          className="fill-foreground/45 text-[10px] tabular-nums">
                                        {hz >= 1000 ? `${hz / 1000}k` : hz}
                                    </text>
                                </g>
                            );
                        })}
                        {[0, -12, -24, -36].map((db) => {
                            const y = 18 + yOf(db) * (height - 42);
                            return (
                                <g key={db}>
                                    <line x1={0} x2={width} y1={y} y2={y}
                                          stroke="currentColor"
                                          className={db === 0 ? 'text-foreground/20' : 'text-foreground/10'}
                                          strokeDasharray={db === 0 ? undefined : '3 5'}/>
                                    <text x={6} y={y - 4} className="fill-foreground/40 text-[10px] tabular-nums">
                                        {db} dB
                                    </text>
                                </g>
                            );
                        })}
                        {channels.map((channel) => (
                            <LarsenGraphChannelLayer
                                key={channel.label}
                                channel={channel}
                                width={width}
                                height={height}
                            />
                        ))}
                    </svg>
                )}
            </div>
            <div className="grid grid-cols-2 gap-x-4 gap-y-1 text-xs md:grid-cols-4">
                {channels.map((channel) => (
                    <GraphLegend key={channel.label} channel={channel}/>
                ))}
            </div>
        </div>
    );
}

export default LarsenNotchGraph;
