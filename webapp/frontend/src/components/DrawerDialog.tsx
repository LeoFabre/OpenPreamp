// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import {useState} from 'react';
import {useMediaQuery} from 'usehooks-ts';
import {Tooltip, TooltipContent, TooltipTrigger} from '@/components/ui/tooltip.tsx';
import {Button} from '@/components/ui/button.tsx';
import {
    Dialog,
    DialogContent,
    DialogDescription,
    DialogHeader,
    DialogTitle,
    DialogTrigger,
} from '@/components/ui/dialog.tsx';
import {
    Drawer,
    DrawerClose,
    DrawerContent,
    DrawerDescription,
    DrawerFooter,
    DrawerHeader,
    DrawerTitle,
    DrawerTrigger,
} from '@/components/ui/drawer.tsx';

interface DrawerDialogProps {
    buttonIcon?: JSX.Element;
    buttonTooltip?: string;
    dialogTitle?: string;
    dialogDescription?: string;
    children?: React.ReactNode;
    forceDialog?: boolean;
}

/**
 * The title-bar icon button that opens the dialog / drawer.
 *
 * Module-level and ref-forwarding on purpose: Radix `*Trigger asChild` passes a
 * ref and its own handlers to its child. Defined inside DrawerDialog's render (as
 * it used to be) it was a new component type on every render and dropped the ref.
 */
const OpenButton = React.forwardRef<HTMLButtonElement, React.ComponentProps<typeof Button> & {tooltip?: string}>(
    function OpenButton({tooltip, children, onClick, ...props}, ref) {
        return (
            <Tooltip>
                <TooltipTrigger asChild>
                    <Button
                        ref={ref}
                        variant={'outline'}
                        size={'icon'}
                        aria-label={tooltip}
                        {...props}
                        onClick={(e) => {
                            // The button sits in a module's title bar, over the accordion
                            // header: never let the click also fold the module.
                            e.stopPropagation();
                            onClick?.(e);
                        }}
                    >
                        {children}
                    </Button>
                </TooltipTrigger>
                {tooltip && (
                    <TooltipContent>
                        <p>{tooltip}</p>
                    </TooltipContent>
                )}
            </Tooltip>
        );
    },
);

export function DrawerDialog({
                                 buttonIcon,
                                 buttonTooltip,
                                 dialogTitle,
                                 dialogDescription,
                                 children,
                                 forceDialog = false,
                             }: DrawerDialogProps) {
    const [open, setOpen] = useState(false)
    const isDesktop = useMediaQuery("(min-width: 768px)")

    if (forceDialog || isDesktop) {
        return (
            <Dialog open={open} onOpenChange={setOpen} modal>
                <DialogTrigger asChild>
                    <OpenButton tooltip={buttonTooltip ?? dialogTitle}>{buttonIcon}</OpenButton>
                </DialogTrigger>
                <DialogContent
                    className="min-w-[95%] h-[90vh] overflow-hidden flex flex-col"
                    // No description → tell Radix so explicitly (else it warns on every open).
                    {...(dialogDescription ? {} : {'aria-describedby': undefined})}
                >
                    {/* Radix requires a DialogTitle for screen readers; without a visible
                        title, keep one visually hidden (falls back to the tooltip text). */}
                    <DialogHeader className={dialogTitle || dialogDescription ? undefined : 'sr-only'}>
                        <DialogTitle>{dialogTitle ?? buttonTooltip ?? 'Settings'}</DialogTitle>
                        {dialogDescription && <DialogDescription>{dialogDescription}</DialogDescription>}
                    </DialogHeader>

                    {/* zone flexible qui ne scrolle pas par elle-même */}
                    <div className="min-h-0 flex-1 overflow-hidden">
                        {children}
                    </div>
                </DialogContent>
            </Dialog>
        )
    }

    return (
        <Drawer open={open} onOpenChange={setOpen} modal={true}>
            <DrawerTrigger asChild>
                <OpenButton tooltip={buttonTooltip ?? dialogTitle}>{buttonIcon}</OpenButton>
            </DrawerTrigger>
            <DrawerContent
                className="h-[90vh] overflow-hidden flex flex-col"
                {...(dialogDescription ? {} : {'aria-describedby': undefined})}
            >
                <DrawerHeader className="text-left">
                    <DrawerTitle>{dialogTitle ?? buttonTooltip ?? 'Settings'}</DrawerTitle>
                    {dialogDescription && <DrawerDescription>{dialogDescription}</DrawerDescription>}
                </DrawerHeader>

                <div className="min-h-0 flex-1 overflow-hidden">
                    {children}
                </div>

                <DrawerFooter className="pt-2">
                    <DrawerClose asChild>
                        <Button variant="outline">Close</Button>
                    </DrawerClose>
                </DrawerFooter>
            </DrawerContent>
        </Drawer>
    );
}