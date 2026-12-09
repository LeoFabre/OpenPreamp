// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Settings › Display › Modules: move each module up or down, show or hide it (stores/moduleLayoutStore.ts).
import {ChevronDown, ChevronUp, Eye, EyeOff} from 'lucide-react';
import clsx from 'clsx';
import {MODULE_LABELS} from '@/lib/moduleIds';
import {resolveOrder, useModuleLayoutStore} from '@/stores/moduleLayoutStore';

const iconBtn = 'inline-flex h-7 w-7 items-center justify-center rounded text-muted-foreground hover:bg-accent hover:text-foreground disabled:pointer-events-none disabled:opacity-25';

export function ModuleLayoutSettings() {
    const order = resolveOrder(useModuleLayoutStore((s) => s.order));
    const hidden = useModuleLayoutStore((s) => s.hidden);
    const {move, setHidden, reset} = useModuleLayoutStore.getState();
    return (
        <div className="px-2">
            <ul className="flex flex-col gap-0.5" aria-label="Modules">
                {order.map((id, i) => {
                    const off = hidden.includes(id);
                    const label = MODULE_LABELS[id];
                    return (
                        <li key={id} className="flex items-center gap-1 rounded border border-border/50 px-2 py-0.5">
                            <span className={clsx('flex-1 text-sm', off && 'text-muted-foreground line-through')}>{label}</span>
                            <button type="button" className={iconBtn} disabled={i === 0}
                                    aria-label={`Move ${label} up`} onClick={() => move(id, -1)}>
                                <ChevronUp className="h-4 w-4"/>
                            </button>
                            <button type="button" className={iconBtn} disabled={i === order.length - 1}
                                    aria-label={`Move ${label} down`} onClick={() => move(id, 1)}>
                                <ChevronDown className="h-4 w-4"/>
                            </button>
                            <button type="button" className={iconBtn} aria-pressed={!off}
                                    aria-label={off ? `Show ${label}` : `Hide ${label}`} title={off ? 'Show' : 'Hide'}
                                    onClick={() => setHidden(id, !off)}>
                                {off ? <EyeOff className="h-4 w-4"/> : <Eye className="h-4 w-4"/>}
                            </button>
                        </li>
                    );
                })}
            </ul>
            <div className="flex items-center justify-between gap-2 pt-2 text-xs text-muted-foreground">
                <span>Display only: a hidden module keeps sounding. Saved in this browser.</span>
                <button type="button" className="shrink-0 rounded border border-border px-2 py-1 hover:text-foreground" onClick={reset}>
                    Reset
                </button>
            </div>
        </div>
    );
}
