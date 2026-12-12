# ECE453 MCU Module Template

The **ECE453 MCU Module Template** provides a starting point for students developing custom hardware for the ECE453 course. This project contains the standardized electrical and mechanical interfaces required to create expansion modules compatible with the **ECE453 MCU Carrier Board**.

Students should use this project when developing early hardware prototypes and project-specific peripherals intended to interface with the course development platform.

---

## Overview

The ECE453 MCU Carrier Board hosts a **CY8CPROTO-063-BLE PSoC™ 6 Development Kit** and provides two expansion module sites:

- Module Site 0
- Module Site 1

This template project contains the connector interfaces and design framework necessary to develop custom hardware that can plug directly into either module site.

Using this template helps ensure compatibility with the carrier board and provides a consistent starting point for all ECE453 project teams.

---

# ⚠️ Compatibility Requirements

The module interface defined in this project is standardized across all ECE453 hardware. If you intend to use your board with the ECE453 MCU Carrier Board, you must preserve the existing connector layout and signal assignments.

> **Failure to follow these requirements may result in a board that cannot be installed on the carrier board or does not function correctly.**

## Do Not Modify the 7-Pin Module Connectors

The two 7-pin connectors included in this project define the electrical interface between your module and the carrier board.

When designing your hardware:

- Do not change the pinout of either 7-pin connector.
- Do not reassign signals to different pins.
- Do not remove connector pins.
- Do not add additional signals to the existing connector definitions.
- Do not rotate or mirror connector footprints.
- Do not substitute different connector types.

The connector pinout has been standardized to support all ECE453 module designs and is relied upon by the carrier board hardware.

## Do Not Move Existing Connectors

The connector footprints included in this template have been placed to match the mechanical dimensions of the ECE453 MCU Carrier Board.

When editing the PCB:

- Do not move the existing connector footprints.
- Do not change connector spacing.
- Do not modify connector orientation.
- Do not alter mechanical features required for proper installation.

Moving the connectors may prevent your module from physically fitting the carrier board.

## What You Can Modify

Students are encouraged to modify all project-specific circuitry outside the standardized interface area.

Examples include:

- Sensors
- Displays
- Wireless modules
- Power circuitry
- Custom analog circuits
- LEDs and user interfaces
- Test and debug connectors

Design your project around the provided connector interface rather than modifying the interface itself.

---

## Features

- Compatible with the ECE453 MCU Carrier Board
- Standardized module interface
- Access to common MCU peripherals
- Course-maintained Altium libraries
- Designed for rapid prototyping and iteration
- Supports student-developed expansion hardware

---

## Getting the Repository

This project uses Git submodules. To ensure all required files are available, clone the repository using the `--recurse-submodules` option.

### Recommended Checkout Method

```bash
git clone --recurse-submodules https://git.doit.wisc.edu/engr/ece/cmpe_courses/public/ece453/altium/ece453-mcu-module.git 
cd ece453-mcu-module
```

### Existing Clone

If you previously cloned the repository without submodules, run:

```bash
git submodule update --init --recursive
```

### Updating After Pulling Changes

When new commits are available:

```bash
git pull
git submodule update --init --recursive
```

### Verify Submodules

To verify that all submodules have been checked out correctly:

```bash
git submodule status
```

If commit hashes are displayed for each submodule, the checkout completed successfully.

> **Important:** Some required libraries and supporting files are provided through Git submodules. If submodules are not initialized, you may see missing symbols, footprints, or project resources.

---

## Staff Parts Libraries

This repository includes a `staff_parts` directory containing Altium libraries developed and maintained by ECE453 instructional staff.

> **The `staff_parts` libraries should be treated as read-only. Do not modify any files in this directory.**

The staff libraries may receive updates throughout the semester to:

- Fix schematic symbols
- Correct PCB footprints
- Add new components
- Improve library organization

Modifying files within `staff_parts` can create merge conflicts and may prevent you from successfully receiving future library updates.

### Creating New Components

If you need a component that is not already available:

1. Create a new project-specific schematic library (`.SchLib`).
2. Create a new project-specific PCB library (`.PcbLib`).
3. Add your custom symbols and footprints to those libraries.
4. Link components using standard Altium workflows.
5. Commit those libraries to your repository.

### Modifying Existing Components

If an existing component requires modification:

1. Copy the symbol and/or footprint into your own project library.
2. Make the required modifications in your project library.
3. Use the modified component from your library.

**Do not edit the original component in `staff_parts`.**

This approach allows your team to continue receiving updates from the course-maintained libraries while preserving any project-specific customizations.

---

## Recommended Development Workflow

1. Clone the repository using the submodule instructions above.
2. Open the project in Altium Designer.
3. Review the module interface and available signals.
4. Create project-specific libraries as needed.
5. Add your custom circuitry.
6. Validate the schematic and PCB design.
7. Manufacture and assemble your prototype.
8. Test the board using the ECE453 MCU Carrier Board.
9. Iterate and refine your design.

---

## Related Projects

### ECE453 MCU Carrier Board

The carrier board hosts the CY8CPROTO-063-BLE development kit and provides:

- Module Site 0
- Module Site 1

Modules designed from this template are intended to plug directly into the carrier board.

---

## Getting Help

If you encounter issues with:

- Connector compatibility
- Carrier board integration
- Staff libraries
- Altium project setup
- PCB design rules

consult the course staff before modifying the standardized module interface.

---

## License

This project is provided for educational use within ECE453. Refer to the repository license file for licensing and usage information.