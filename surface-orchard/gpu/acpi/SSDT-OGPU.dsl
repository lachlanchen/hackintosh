// Optional SB2-only cold-boot experiment. Never add to the normal boot profile.
DefinitionBlock ("", "SSDT", 2, "ORCHRD", "SB2GPON", 1)
{
    External (\_SB.SHPS._HID, StrObj)
    External (\_SB.SHPS._DSM, MethodObj)
    External (\_SB.GGIV, MethodObj)
    External (\_SB.PCI0.RP05._ADR, MethodObj)
    External (\_SB.PCI0.RP05.DGVI, FieldUnitObj)

    Scope (\_SB)
    {
        Device (OGPU)
        {
            Name (_HID, "ORCH0001")
            Name (ONCE, Zero)
            Name (RSLT, Zero)
            Name (GUID, ToUUID ("5515a847-ed55-4b27-8352-cd320e10360a"))

            Method (_INI, 0, Serialized)
            {
                If (ONCE) { Return () }
                ONCE = One
                RSLT = One // Not the intended platform.
                If (!\_OSI ("Darwin")) { Return () }
                If (!CondRefOf (\_SB.SHPS._HID) || !CondRefOf (\_SB.SHPS._DSM) ||
                    !CondRefOf (\_SB.GGIV) || !CondRefOf (\_SB.PCI0.RP05._ADR) ||
                    !CondRefOf (\_SB.PCI0.RP05.DGVI)) { Return () }
                If ((\_SB.SHPS._HID != "MSHW0153") ||
                    (\_SB.PCI0.RP05._ADR () != 0x001C0004)) { Return () }

                RSLT = 2 // Presence is NOT inferred from the model or from AC power.
                If (\_SB.GGIV (0x02020004) != One) { Return () }
                RSLT = 3 // Powered already: leave the existing device alone.
                If (\_SB.GGIV (0x02020003) != Zero) { Return () }
                RSLT = 4 // Firmware does not advertise presence notifications.
                Local0 = \_SB.SHPS._DSM (GUID, One, Zero, Package () {})
                If (ObjectType (Local0) != 3) { Return () } // Buffer
                If (SizeOf (Local0) < One) { Return () }
                If (!(DerefOf (Local0 [Zero]) & 0x20)) { Return () }

                // Re-sample after the capability query. Do not synthesize a
                // removal, call _OFF, cycle power, or retry on failure.
                RSLT = 2
                If (\_SB.GGIV (0x02020004) != One) { Return () }
                RSLT = 3
                If (\_SB.GGIV (0x02020003) != Zero) { Return () }
                RSLT = 5 // One firmware request; result is not PCI enumeration.
                Local0 = \_SB.SHPS._DSM (GUID, One, 5, One)
                If (ObjectType (Local0) != 3) { Return () }
                If (SizeOf (Local0) != One) { Return () }
                If (DerefOf (Local0 [Zero]) != Zero) { Return () }
                RSLT = 6 // ACK without power-good.
                If (\_SB.GGIV (0x02020003) != One) { Return () }
                RSLT = 7 // Powered, but firmware did not read this GTX 1060.
                If (\_SB.PCI0.RP05.DGVI != 0x1C2010DE) { Return () }
                RSLT = 8 // Firmware read exact ID; Darwin PCI attach still unproven.
            }
        }
    }
}
