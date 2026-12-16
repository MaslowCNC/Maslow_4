/* List of files and sections to place in RAM instead of FLASH */
/* See README.md in this directory for a complete explanation */

/* Maslow: only the vtables (.rodata._ZTV*) of these files go in RAM.  The patterns
   used to be (.rodata .rodata.* .xt.prop .xt.prop.*), which also loaded the files'
   string literals (6.7 KB) and their .xt.prop sections (16.5 KB of linker bookkeeping
   that nothing reads at run time) into data RAM. */

    *Laser.cpp.o(.rodata._ZTV*)

    /* All files whose name ends with Spindle.cpp */
    **Spindle.cpp.o(.rodata._ZTV*)

    /* Motors */
    *Motor.cpp.o(.rodata._ZTV*)
    *Dynamixel2.cpp.o(.rodata._ZTV*)
    *MotorDriver.cpp.o(.rodata._ZTV*)
    *NullMotor.cpp.o(.rodata._ZTV*)
    *RcServo.cpp.o(.rodata._ZTV*)
    *Servo.cpp.o(.rodata._ZTV*)
    *Solenoid.cpp.o(.rodata._ZTV*)
    *StandardStepper.cpp.o(.rodata._ZTV*)
    *StepStick.cpp.o(.rodata._ZTV*)
    *TMC*Driver.cpp.o(.rodata._ZTV*)
    *TrinamicBase.cpp.o(.rodata._ZTV*)
    *TrinamicSpiDriver.cpp.o(.rodata._ZTV*)
    *TrinamicUartDriver.cpp.o(.rodata._ZTV*)
    *UnipolarMotor.cpp.o(.rodata._ZTV*)

    /* Pin Details */
    **Detail.cpp.o(.rodata._ZTV*)
    *PwmPin.cpp.o(.rodata._ZTV*)
    *Pin.cpp.o(.rodata._ZTV*)
	*PinExtenderDriver.cpp.o(.rodata._ZTV*)
	*Extender.cpp.o(.rodata._ZTV*)
