// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {Rainbow} from 'lucide-react';
import {Button} from '@/components/ui/button';
import {setParam} from '@/lib/sushi';
import {makeKey, useParamStore} from '@/stores/paramStore';
import {cn} from '@/lib/utils';

const KEY = makeKey('surface', 'surface', 'LED Rainbow');

/**
 * Navbar toggle: the whole faceplate turns rainbow (ParamId::LED_RAINBOW). The engine clears it at the
 * first pot or KILL gesture on the faceplate; the bridge's 10 Hz re-dump then switches this button off
 * in every open web UI. The state always comes from the parameter, never from local state.
 */
export function RainbowButton() {
    const on = (useParamStore((s) => s.values[KEY]?.v01) ?? 0) >= 0.5;
    return (
        <Button
            size="icon"
            variant="outline"
            aria-label="Rainbow faceplate"
            aria-pressed={on}
            title={on ? 'Rainbow on: move any pot to stop it' : 'Rainbow faceplate'}
            className={cn(on && 'bg-gradient-to-br from-red-500/30 via-green-500/30 to-blue-500/30 border-primary')}
            onClick={() => setParam('surface', 'surface', 'LED Rainbow', on ? 0 : 1)}
        >
            <Rainbow className="h-[1.2rem] w-[1.2rem]" />
        </Button>
    );
}
