#ifndef ACPIFIX_ACPI_DIXY_HID_H
#define ACPIFIX_ACPI_DIXY_HID_H

/*
 * Workspace-wide DIXY ACPI _HID registry definitions.
 * See DIXY_ACPI_HID_REGISTRY.md for allocation rules and number ranges:
 *   - DIXY0000:       invalid / forbidden
 *   - DIXY0001..00FF: top-level reserved range (unassigned)
 *   - DIXY0100..01FF: generic peripheral _HID patches (dsdt-missing-hid)
 *   - DIXY0200..0FFF: reserved for generic virtual/auxiliary devices
 *   - DIXY3000..30FF: Phytium D3000 synthetic ACPI devices
 *   - DIXY9200..92FF: Huawei Hi1620 / Kunpeng 920 synthetic ACPI devices
 *   - DIXYF000..FFFF: test-only / local experimental fixtures (never ship)
 */

#define DIXY_ACPI_VID               "DIXY"

/* Generic peripheral _HID patches (DIXY0100..01FF) */
#define DIXY_HID_SC16IS750          DIXY_ACPI_VID "0101"
#define DIXY_HID_RX8900             DIXY_ACPI_VID "0102"

/* Huawei Hi1620 synthetic devices (DIXY9200..92FF) */
#define DIXY_HID_HI1620_NIC_SUBCTRL DIXY_ACPI_VID "9201"
#define DIXY_HID_HI1620_CPU_PLL     DIXY_ACPI_VID "9202" /* See DIXY_ACPI_HID_REGISTRY.md */

#endif /* ACPIFIX_ACPI_DIXY_HID_H */
