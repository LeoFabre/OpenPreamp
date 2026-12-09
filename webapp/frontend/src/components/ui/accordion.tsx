// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from "react"
import * as AccordionPrimitive from "@radix-ui/react-accordion"
import {ChevronDownIcon} from "lucide-react"

import {cn} from "@/lib/utils"

function Accordion({
                       ...props
                   }: React.ComponentProps<typeof AccordionPrimitive.Root>) {
    return <AccordionPrimitive.Root data-slot="accordion" {...props} />
}

function AccordionItem({
                           className,
                           ...props
                       }: React.ComponentProps<typeof AccordionPrimitive.Item>) {
    return (
        <AccordionPrimitive.Item
            data-slot="accordion-item"
            className={cn("border-b last:border-b-0", className)}
            {...props}
        />
    )
}

function AccordionTrigger({
                              className,
                              children,
                              titleBarChildren,
                              ...props
                          }: React.ComponentProps<typeof AccordionPrimitive.Trigger> & { titleBarChildren?: React.ReactNode }) {
    return (
        // Title-bar controls (a module's settings button) are a SIBLING of the
        // trigger, not a child: a <button> inside the trigger <button> is invalid
        // HTML, and a click on it would also fold the module. They are laid over
        // the trigger's right edge, just left of the chevron (trigger padding + chevron +
        // 1rem: 1.25+1+1 on a phone, 2+1+1 from sm — matches NexusModule's px-5 / sm:px-8).
        <AccordionPrimitive.Header className="relative flex">
            <AccordionPrimitive.Trigger
                data-slot="accordion-trigger"
                className={cn(
                    "focus-visible:border-ring focus-visible:ring-ring/50 flex flex-1 items-start justify-between gap-4 rounded-md py-4 text-left text-sm font-medium transition-all outline-none hover:underline focus-visible:ring-[3px] disabled:pointer-events-none disabled:opacity-50 [&[data-state=open]_svg]:rotate-180",
                    className
                )}
                {...props}
            >
                {/* Keep the title clear of the title-bar controls laid over the right edge. */}
                <span className={cn('min-w-0 flex-1', titleBarChildren && 'pr-12')}>{children}</span>
                <span className="flex h-9 shrink-0 items-center">
                    <ChevronDownIcon
                        className="text-muted-foreground pointer-events-none size-4 shrink-0 transition-transform duration-200"/>
                </span>
            </AccordionPrimitive.Trigger>
            {titleBarChildren && (
                <div className="absolute top-4 right-[3.25rem] sm:right-16 flex items-center">
                    {titleBarChildren}
                </div>
            )}
        </AccordionPrimitive.Header>
    )
}

function AccordionContent({
                              className,
                              children,
                              ...props
                          }: React.ComponentProps<typeof AccordionPrimitive.Content>) {
    return (
        <AccordionPrimitive.Content
            data-slot="accordion-content"
            className="data-[state=closed]:animate-accordion-up data-[state=open]:animate-accordion-down overflow-hidden text-sm"
            {...props}
        >
            <div className={cn("pt-0 pb-4", className)}>{children}</div>
        </AccordionPrimitive.Content>
    )
}

export {Accordion, AccordionItem, AccordionTrigger, AccordionContent}
