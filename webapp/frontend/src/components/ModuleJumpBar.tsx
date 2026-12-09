// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// One button per visible module, in the page's order, in the sticky header under the navbar (TempNavbar).
// It stays on top when the navbar hides. A click scrolls that module to the middle of what the header
// leaves visible, or, if the module is taller than that, its top just under the header. While that scroll
// runs the navbar keeps its state (TempNavbar skips scroll events while <html data-module-jump> is set),
// so the header measured here is the header the module lands under.
//
// Keys 1..9 jump to the n-th button (Leo, 2026-12-03). Read from the PHYSICAL key (e.code), so the
// unshifted AZERTY row ("&", "é"...) and the numpad work too. Ignored while typing, with Cmd/Ctrl/Alt
// (Cmd+1 stays the browser's) and while a dialog (settings) is open.
import {MODULE_LABELS, moduleAnchorId, type ModuleId} from '@/lib/moduleIds';
import {useEffect} from 'react';
import {useVisibleModules} from '@/stores/moduleLayoutStore';

function scrollToModule(id: ModuleId) {
    const el = document.getElementById(moduleAnchorId(id));
    if (!el) return;
    const r = el.getBoundingClientRect();
    const header = Math.max(0, document.getElementById('app-header')?.getBoundingClientRect().bottom ?? 0);
    const room = window.innerHeight - header;
    const above = r.height >= room ? 8 : (room - r.height) / 2;
    const ds = document.documentElement.dataset;
    ds.moduleJump = '1';
    const done = () => { delete ds.moduleJump; };
    window.addEventListener('scrollend', done, {once: true});
    setTimeout(done, 1500);   // no scrollend (older WebKit, or nothing to scroll)
    window.scrollTo({top: Math.max(0, window.scrollY + r.top - header - above), behavior: 'smooth'});
}

function isTyping(t: EventTarget | null): boolean {
    return t instanceof HTMLElement
        && (t.isContentEditable || t.tagName === 'INPUT' || t.tagName === 'TEXTAREA' || t.tagName === 'SELECT');
}

export function ModuleJumpBar() {
    const modules = useVisibleModules();
    useEffect(() => {
        const onKey = (e: KeyboardEvent) => {
            if (e.metaKey || e.ctrlKey || e.altKey || e.repeat || isTyping(e.target)) return;
            if (document.querySelector('[role="dialog"], [role="alertdialog"]')) return;
            const m = /^(?:Digit|Numpad)([1-9])$/.exec(e.code);
            const id = m && modules[Number(m[1]) - 1];
            if (!id) return;
            e.preventDefault();
            scrollToModule(id);
        };
        window.addEventListener('keydown', onKey);
        return () => window.removeEventListener('keydown', onKey);
    }, [modules]);
    return (
        <nav aria-label="Modules" className="flex h-9 items-center gap-1.5 overflow-x-auto px-2 md:px-4 scrollbar-thin">
            {modules.map((id, i) => (
                <button
                    key={id}
                    type="button"
                    title={i < 9 ? `Key ${i + 1}` : undefined}
                    onClick={() => scrollToModule(id)}
                    className="shrink-0 whitespace-nowrap rounded-full border border-white/15 bg-black/20 px-2.5 py-0.5 text-[11px] text-muted-foreground transition-colors hover:bg-white/10 hover:text-foreground"
                >
                    {i < 9 && <span className="mr-1 tabular-nums opacity-50">{i + 1}</span>}
                    {MODULE_LABELS[id]}
                </button>
            ))}
        </nav>
    );
}
