// SPDX-License-Identifier: GPL-2.0-only
// Synthetic ACPI sensor for a disposable guest. Temperatures are in 0.1 K.
DefinitionBlock ("", "SSDT", 2, "UKEQA", "THERMLAB", 1)
{
    Scope (\_SB)
    {
#ifdef PASSIVE_WARNING
        Device (FCOL)
        {
            Name (_HID, "UKE0001")
        }
#endif
        ThermalZone (TLAB)
        {
            Name (_CRT, 3500)
            Name (_TZP, 10)
            Name (READ, Zero)
            Name (DIVR, Zero)
#ifdef PASSIVE_WARNING
            Name (_PSV, 3200)
            Name (_TC1, 1)
            Name (_TC2, 1)
            Name (_TSP, 10)
            Name (_PSL, Package () { \_SB.FCOL })
#endif
            Method (_TMP, 0, Serialized)
            {
                Increment (READ)
#ifdef PASSIVE_WARNING
                If (LGreater (READ, 15))
                {
                    Return (3600)
                }
                If (LGreater (READ, 8))
                {
                    Return (3300)
                }
#endif
                If (LGreater (READ, 8))
                {
#ifdef CROSS_TRIP
                    Return (3600)
#endif
#ifdef LOSE_SENSOR
                    Return (One / DIVR)
#endif
                }
                Return (3000)
            }
        }
    }
}
