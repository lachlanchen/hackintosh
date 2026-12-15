// SPDX-License-Identifier: GPL-2.0-only
static bool clockCaller(task_t task)
{
    return kauth_getuid()==0 && task && task==current_task() &&
        IOUserClient::clientHasPrivilege(task,kIOClientPrivilegeAdministrator)==kIOReturnSuccess;
}

IOReturn MarvellW8897UserClient::sMeasureStationClock(MarvellW8897UserClient *self,void *,
                                                       IOExternalMethodArguments *)
{
    if (!clockCaller(self->fTask)) return kIOReturnNotPrivileged;
    if (!self->fOwner || self->isInactive() || self->getProvider()!=self->fOwner)
        return kIOReturnNotReady;
    return self->fOwner->stationTimebase(true,nullptr);
}

IOReturn MarvellW8897UserClient::sReportStationClock(MarvellW8897UserClient *self,void *,
                                                      IOExternalMethodArguments *args)
{
    if (!clockCaller(self->fTask)) return kIOReturnNotPrivileged;
    if (!args || !args->scalarOutput || args->scalarOutputCount!=4)
        return kIOReturnBadArgument;
    if (!self->fOwner || self->isInactive() || self->getProvider()!=self->fOwner)
        return kIOReturnNotReady;
    return self->fOwner->stationTimebase(false,args->scalarOutput);
}
