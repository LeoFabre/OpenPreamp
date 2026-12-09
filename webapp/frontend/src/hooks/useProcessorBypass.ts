// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {useEffect, useRef, useState} from 'react';
import {getProcessorBypass, onBridgeState, setProcessorBypass} from '@/lib/sushi.ts';

/**
 * Controlled sushi processor bypass state. Bypass is not a parameter (it goes
 * through AudioGraphController.Set/GetProcessorBypassState), so it cannot ride
 * the param store: this hook hydrates once per connection and echoes sets
 * optimistically, mirroring setParam's behavior.
 */
export function useProcessorBypass(processorName: string): {
    /** null until hydrated from the device. */
    bypassed: boolean | null;
    setBypassed: (b: boolean) => void;
} {
    const [bypassed, setBypassedState] = useState<boolean | null>(null);
    const hydratedRef = useRef(false);

    useEffect(() => {
        hydratedRef.current = false;
        return onBridgeState((s) => {
            if (s.readyState !== 1 || hydratedRef.current) return;
            hydratedRef.current = true; // hydrate once per connection
            void getProcessorBypass(processorName).then((b) => {
                if (b === null) {
                    // processor not in the registry (yet) — retry on a later push
                    hydratedRef.current = false;
                    return;
                }
                setBypassedState(b);
            });
        });
    }, [processorName]);

    const setBypassed = (b: boolean) => {
        setBypassedState(b); // optimistic local echo
        void setProcessorBypass(processorName, b);
    };

    return {bypassed, setBypassed};
}
