// SPDX-License-Identifier: GPL-2.0-only
// Synthetic ACPI sensor for a disposable guest. Temperatures are in 0.1 K.
DefinitionBlock ("", "SSDT", 2, "UKEQA", "THERMLAB", 1)
{
    Scope (\_SB)
    {
        ThermalZone (TLAB)
        {
            Name (_CRT, 3500)
            Name (_TZP, 10)
            Name (READ, Zero)
            Name (DIVR, Zero)
            Method (_TMP, 0, Serialized)
            {
                Increment (READ)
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
