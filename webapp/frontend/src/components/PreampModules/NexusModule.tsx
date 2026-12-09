// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {useState} from 'react';
import {Card} from "@/components/ui/card.tsx";
import {FitText} from '@/components/FitText.tsx';
import {Accordion, AccordionContent, AccordionItem, AccordionTrigger} from '@/components/ui/accordion.tsx';

interface NexusModuleProps {
    moduleName: string;
    children: React.ReactNode;
    titleBarChildren?: React.ReactNode;
}

export function NexusModule({
                                moduleName,
                                children,
                                titleBarChildren,
                            }: NexusModuleProps) {
    const [open, setOpen] = useState(true);
    // Folded, a module is just its title bar: the card drops its own vertical padding (the trigger keeps
    // its py-4, which the settings button's top-4 is aligned on).
    return (
        // The padding glides with the content's own height animation (tw-animate-css accordion: 0.2 s ease-out).
        <Card className={`flex-row w-full bg-purple-950/10 transition-[padding] duration-200 ease-out ${open ? '' : 'py-0'}`}>
            <Accordion
                type="single"
                collapsible
                className="w-full"
                value={open ? 'item-1' : ''}
                onValueChange={(v) => setOpen(v === 'item-1')}
            >
                <AccordionItem value="item-1">
                    <AccordionTrigger
                        titleBarChildren={titleBarChildren}
                        // The title is sized to its width (FitText: Univox Dubplex is very wide), and
                        // the side padding is smaller on a phone; the settings button is placed from
                        // the same padding (see AccordionTrigger's title-bar slot).
                        className={"flex grow min-w-0 font-dubplex font-normal text-shadow-purple-700/40 text-shadow-sm px-5 sm:px-8"}>
                        <FitText min={10} max={24} group="module-titles" wrap className="min-h-9">{moduleName}</FitText>
                    </AccordionTrigger>
                    <AccordionContent
                        className="flex grow flex-row gap-4 text-balance overflow-auto justify-center px-3 md:px-4">
                        {children}
                    </AccordionContent>
                </AccordionItem>
            </Accordion>
        </Card>
    );
}

export default NexusModule;