;------------------
; SNA ROM
;------------------
;
; This Asm file is the source for the 16k sna rom image.
; The Make.bat script will assemble x2 roms:
;   (1) Upper 16k: SnaLauncher.asm (this sna rom - the remote command/launcher code)
;   (2) Lower 16k: A lightly modified version of the original 48K ROM (48KROM.asm)
; A final 32k ROM is built by joining the two 16k ROM images.
;
;-----------------------------------------------------------------------------------
;
; _Make.bat will build everything and put the build rom in output/EPROM_PAIR.bin
;
;-----------------------------------------------------------------------------------
;
; The modified stock ROM (48KROM.asm) has been altered in areas that are never used. 
; I've stayed away from anything used in Spectrum games. e.g. The 0xFF padding for 
; IM 2 vectors remains untouched, as most 48k games rely on it.
;
; Note: Diagnostic ROM (Origin 0x2000)
;       Jumped to at startup via a hardware switch on ROM address line A13
;       (+5V for TEST MODE mapping to 0x2000, or normal pass-through for 0x0000)
;
; Tested on both 48K and 128K machines (using '_ROMCS' & 'ROM1_OE').
; - 48K: _ROMCS (edge 25B) is NOT USED on +2a/b or +3 boards.
; - PCB now includes jumper labeled "BOOT128" which allows 128K machines to access 
;   the sna ROM on 48K machines. In fact it could just be solder blob/bridge and 
;   has no effect on 48k machines.
;   128k needs longer pause for a80 reset - see Arduino code 'Z80Bus::resetZ80()'
;
;******************************************************************************
;   CONSTANTS
;******************************************************************************
SCREEN_START                EQU $4000
SCREEN_END                  EQU $57FF
SCREEN_SIZE                 EQU SCREEN_END - SCREEN_START + 1 ; 6144 bytes

SCREEN_ATTRIBUTES_START     EQU $5800
SCREEN_ATTRIBUTES_END       EQU $5AFF
SCREEN_ATTRIBUTES_SIZE      EQU SCREEN_ATTRIBUTES_END - SCREEN_ATTRIBUTES_START + 1 ; 768 bytes

LOADING_COLOUR_MASK			EQU %00000001 ; flashing border while loading data

;CYBERNOID_ROM48K_ADDRESS    EQU $386E	; 48K Speccy ROM holds $FF here	for Cybernoid AY music check

;******************************************************************************
;   MACRO SECTION
;******************************************************************************

;--------------------------------
; READ_ACC_WITH_HALT - Reads an 8-bit value from Arduino into the Accumulator (A)
;
; Usage Example:
;   READ_ACC_WITH_HALT  ; Read a byte into A
;
; Note: We use halting like this to give us a synchronization point with the Arduino.
; Once HALT is reached, the Arduino takes over via NMI. 
MACRO READ_ACC_WITH_HALT 
	halt  				;   HALT pauses Z80 until NMI (from Arduino) resumes execution.
    in a, ($1f)  
ENDM

;--------------------------------

; READ_PAIR_WITH_HALT - Reads a 16-bit value sent from Arduino into a register pair
; **DO NOT USE BC AS DESTINATION** - Macro uses C for I/O port ($1F)
MACRO READ_PAIR_WITH_HALT ,reg_low,reg_high  
    halt
    in reg_low, (c)  ; Read lower byte
    halt
    in reg_high, (c)  ; Read higher byte
ENDM

;--------------------------------
; SET_BORDER - Sets the border color
;	0 - Black, 1 - Blue, 2 - Red,  	 3 - Magenta, 
;	4 - Green, 5 - Cyan, 6 - Yellow, 7 - White
; **Usage Example:**
;   SET_BORDER 4   ; Set border color to Green
;
MACRO SET_BORDER ,colour 
    ld a, colour 
    AND %00000111	;  only lower 3 bits are used
    out ($FE), a  
ENDM
;--------------------------------

;******************
;*** CODE START ***
;******************
ORG $0000


; **************************************************************************************
; DEBUG VIA EMULATOR
;DI
;;; JP  0x2000   ; RAM TEST (for quick sanity check via emulator)
;JP MUSIC_INIT   ; AY-3 MUSIC TESTER
; **************************************************************************************


L0000:  
	DI           
	; This stack is only for menu use (this does not include the in-game menu)
	; Note: At game loading time, SP is reassigned with 'command_SetStack' from the Arduino.
	;       We use screen memory for the temp stack (our stack usage is only 1 deep!) while restoring the game.
	ld SP,0xFFFF

	;Stack Behavior - 	The stack grows downward.
	;					PUSH: sp -= 2; stores value at (sp).
	;					POP: loads value from (sp); sp += 2.
	;
	;*** IMPORTANT WARNINGS ***:
	; Code limitations when using "command_*":
	; Total stack usage must be only 1 level deep (2 bytes, just one push).
	; Do NOT use PUSH/POP around interrupts! (Interrupts automatically push PC onto the stack).
	; (While in the main menu code, it's okay to use the stack normally.)
	;
	SET_BORDER 0
	; hide screen - black
	jp ClearScreenAttributes_ForStartup_StackAbused
return_ClearScreenAttributes_ForStartup_StackAbused:
	
    ;------------------------------------------
	
    ; Could be 128k : Starting with bank 0 selected - will leave 128K paging unlocked (48k will not care)
	LD A, %00000000
    LD BC, $7FFD     
    OUT (C), A  
	
    ;------------------------------------------

	HALT  ; Synchronize with Arduino 
	; SET_BORDER 6   ; DEBUG
	jp mainloop

; -------------------------------------------------------------------------
	IF $ > $0038
	.ERROR "CODE OVERLAPS"
	ENDIF
; -------------------------------------------------------------------------

;----------------------------------------------------------------------------------
; MASKABLE INTERRUPT (IM 1) - Vector: 0x0038  
; Note: 'EI' is intentionally omitted - we don't use IM1 in the usual way.  
ORG $0038
L0038:   
	RET 	; 10 t-states

;------------------------------------------------------
; Write the 128K paging register ($7FFD).
; Input: one byte from Arduino in A.
; The caller must keep bit 5 clear until all required banks are loaded.
command_PageRam7FFD:
    READ_ACC_WITH_HALT
    LD BC, $7FFD
    OUT (C), A
    JP mainloop

;------------------------------------------------------
; Test if $7FFD pages RAM banks (Avoiding stack since it could get swapped out)
command_Detect128K:
    jp  Detect128K  ; avoid stack for this one
Detect128K_RET:
    // Send result
    OUT ($1F), A  ; 0=48K,  1=128K
    HALT
    JP mainloop

;------------------------------------------------------


;----------------------------------------------------------------------------------

; -------------------------------------------------------------------------
	IF $ > $0066
	.ERROR "CODE OVERLAPS"
	ENDIF
; -------------------------------------------------------------------------

; notes: NMI Z80 timings
; 		 Push PC onto Stack: 10/11 T-states
; 		 RETN Instruction:   14 T-states.
;----------------------------------------------------------------------------------
; NON-MASKABLE INTERRUPT (NMI) - Vector: 0x0066  
; The HALT instruction and this NMI are used for synchronization with the Arduino.  
; The Arduino monitors the HALT line and triggers the NMI to let the Z80 exit the HALT state. 
;			
ORG $0066   ; Must occupy exactly 14 bytes
L0066:
    ; -------------------------------------------------------------------------
    ; NMI handling: NMI copies IFF1 to IFF2 and clears IFF1, disabling maskable 
	; interrupts. Usually, a 'RETN' is required to restore IFF1 from IFF2.
    ;
    ; Note: We should aim to restore interrupts, this rule is intentionally 
    ; broken during in-game menu activation, where we perform bank switching 
    ; and trap the main loop in a 'JR -2' state.
    ; -------------------------------------------------------------------------
    RETN     ; In File Browser mode, we exit the NMI immediately.
    NOP
    NOP
    ; -------------------------------------------------------------------------
    ; The following NOPs provide a landing zone for the mirror ROM's idle loop.
    ; The stock ROM uses a "jr -2" infinite loop here. If NMI triggers while in the loop
	; it will safely break out regardless of whether it hit the loops opcode or the operand.
    ; -------------------------------------------------------------------------
    NOP   ; Pad for mirror ROM 'jr -2'
    NOP   

    ; Additional padding to maintain the 14-byte requirement
    NOP
    NOP
    NOP
    NOP
    NOP
    
    JP .IngameHook_SaveState

;------------------------------------------------------
;******************
; *** MAIN LOOP ***
;******************
mainloop:
	ld c,$1F  
	READ_PAIR_WITH_HALT h,l  ; HL = jump address
 	JP (hl) ; 
;----------------------------------------------------------------------------------

;-------------------------------
; Jump Table
ORG $00D0
	jp command_SetBorder				; 1
	jp command_TransmitKey			
	jp command_Fill					
	jp command_Transfer				
	jp command_Copy					
	jp command_Copy32				
	jp command_VBL_Wait				
	jp command_SetStack				
	jp command_RestoreGameAndExecute				
	jp command_reverse_fill8	
	jp command_SendData					; 11
	jp command_Poke						; 12
	jp Command_ClearAllRam				; 13
	jp Command_ClearScreenAttributes	; 14
	jp Command_ClearBitmapScreen		; 15
    jp Command_PlayClick	            ; 16
    jp command_Copy32x7WithFixedStride  ; 17
    jp command_PageRam7FFD              ; 18
    jp command_Detect128K               ; 19
;------------------------------------------------------
;	IF $ > $00D0+(15*3)
;		.ERROR "TABLE GROWN!"
;	ENDIF
;------------------------------------------------------


;------------------------------------------------------
;------------------------------------------------------
; REMOTE COMMAND SECTION (routines called via main loop)
;------------------------------------------------------
;------------------------------------------------------


;-------------------------------
; Debugging support - NOP 
command_SetBorder:
	READ_ACC_WITH_HALT
	AND %00000111	;  lower 3 bits for border
    out ($FE), a  
	jp mainloop

;------------------------------------------------------
; Transmit Data to Arduno 
; Note: Output goes via a 74HC574PW and has it's own a supporting circuit low-to-high transition (CLK)
command_SendData:	
	READ_PAIR_WITH_HALT d,e  ; DE = amount 
 	READ_PAIR_WITH_HALT h,l  ; HL = start address 

.transmitLoop:
	ld a,(hl)
	OUT ($1f), A    	  ; value will be latched (Game cart uses ic: 74HC574PW)
	halt				  ; Sync with Arduino
    inc hl		
    DEC de
    LD A, d     
    OR e        
    JP NZ, .transmitLoop 
	jp mainloop

;------------------------------------------------------

;------------------------------------------------------
; Small Memory Fill (byte amount)
; Input: Buffer end address, total fill count (byte), fill byte value (byte)
;------------------------------------------------------
command_reverse_fill8:  

    READ_PAIR_WITH_HALT h,l ; HL = buffer end address (fill backwards) 
    halt                     ; Synchronization 
    in b,(c)                 ; B = total fill amount/count
    READ_ACC_WITH_HALT       ; A = fill byte value

    LD IX, 0
    ADD IX, SP               ; save SP

CheckParity:
    BIT 0, B                 ; odd or even count?
    JR Z, StartEvenFill      

HandleOddByte:
	DEC HL
	LD (HL),a
    DEC B                    ; B is now even
    JR Z, RestoreSP    		 ; zero (only when initial count of 1)

StartEvenFill:
    SRL B                    ; count/2 to give no# PUSH operations
	LD SP, HL                ; Point SP to the end address for the PUSH trick

	LD H, A                  ; fill byte
    LD L, A                  ;  "
FillLoopOptimized:
    PUSH HL                  ; x2 byte fill
    DJNZ FillLoopOptimized   
   
RestoreSP:
	LD SP,IX               
    jp mainloop             

;------------------------------------------------------
; Read Keyboard / Transmit key (0 none)
command_TransmitKey:
;------------------------------------------------------
	JP GET_KEY            ; Returns key in A
GET_KEY_RET:		  ; (jump back - avoid stack usage)
    OUT ($1F), A    		  ; Game cart latches value (latch ic: 74HC574PW)
	halt				  ; Halt line - Arduino knows is safe to #EO and read new value from latch
	jp mainloop

;------------------------------------------------------
; Fill Memory 
; Input: DE = Count, HL = Start Addr, A = Fill Byte
;------------------------------------------------------
command_Fill:
    READ_PAIR_WITH_HALT d,e    ; DE = Count
    READ_PAIR_WITH_HALT h,l    ; HL = Start
    halt
    in a,(c)                   ; A = Fill byte
    
    ; Save original SP
    ld ix, 0
    add ix, sp 
         
    ; Handle Odd Byte (if any)
    bit 0, e                   
    jr z, .EvenStart
    ld (hl), a                 
    inc hl                     
    dec de                     
    
.EvenStart:
    ; SP needs to point to (Start + Count) 
    add hl, de                 ; HL = End of buffer
    ld sp, hl                  ; SP points to the end
    
    ; Prepare fill pattern in HL (PUSH will write 2 bytes at a time)
    ld h, a                    ; HL = Fill Word
    ld l, a                    
    
    ; Divide count by 2 for word-based fill
    srl d                      ; high byte of count/2
    rr e                       ; low byte of count/2
    
    ; Process 256-word blocks (if A > 0)
    ld a, d                    ; A = high byte
    or a
    jr z, .Remainder           ; Skip if no full blocks
    
.LoopBlocks:
    ld b, 0                    ; 256 iterations
.LoopInner:
    push hl
    djnz .LoopInner            ; Loops 256 times
    dec a
    jr nz, .LoopBlocks         ; Continue until high byte is 0
    
.Remainder:
    ; Process remaining words (E)
    ld a, e
    or a
    jr z, .Done
    ld b, a
.LoopRem:
    push hl
    djnz .LoopRem              ; Process remainder (1 to 255)

.Done:
    ld sp, ix                  ; Restore SP
    jp mainloop


;---------------------------------------------------
; Receive Data Transfer from Arduino (flashes border)
command_Transfer:  
;---------------------------------------------------
	halt
	in b,(c)  					; B = transfer size
	READ_PAIR_WITH_HALT h,l 	; HL = destination

readDataLoop:
	halt
	ini   						; (HL)<-(C), B<-B-1, HL<-HL+1	[16]
	JP nz,readDataLoop			;								[10]
	ld a,R
	AND LOADING_COLOUR_MASK  	; Use data for border flash
	out ($fe), a
	jp mainloop

;------------------------------------------------------
; Receive Data Transfer from Arduino
command_Copy: 
;------------------------------------------------------
	; Same as TRANSFER DATA but without the flashing border.
	halt							; Synchronizes with Arduino (NMI to continue)
	in b,(c)  				; The transfer size: 1 byte
	READ_PAIR_WITH_HALT h,l	; HL = Destination address
CopyLoop:
	halt		 			; Synchronizes with Arduino (NMI to continue)
	; was...	
	; in a,($1f)   			; Read a byte from the z80 I/O port [11]
	;	ld (hl),a	 		;	 write to memory				[7]
	;   inc hl				;									[6]	
	;	djnz CopyLoop  		; read loop							[13] TOTAL: [37 t-states]
	ini   				; (HL)<-(C), B<-B-1, HL<-HL+1		[16]
	JP nz,CopyLoop		;									[10]

  jp mainloop 			; done - back for next transfer command

;------------------------------------------------------
; Receive Data Transfer from Arduino (32 bytes)
command_Copy32: 
;  ini: [HL]:=port[BC], HL:=HL+1, B:=B-1, Z is set if BC == 0
;------------------------------------------------------
	READ_PAIR_WITH_HALT h,l	; HL = Destination address
	REPT 32					; transfer x32 bytes [total:640 t-states]
	halt					; [4]
	ini						; [16] 
	ENDM
  JP mainloop 			; done - back for next transfer command

;--------------------------------------------------------
; Wait for the 50Hz maskable interrupt
command_VBL_Wait:  
;--------------------------------------------------------
    ; Enable Interrupt Mode 1 (IM 1) to use the default Spectrum interrupt handler at $0038.  
    ; This will trigger an interrupt at 50Hz (every 20ms) at address $0038 (default ISR).
    ; NOTE: Our ISR does not re-enable interrupts.
    IM 1    ; MASKABLE INTERRUPT (IM 1) - Vector: 0x0038  
    EI 
    ; We use HALT here to pause execution until the next interrupt occurs. Giving us a 20ms delay 
	; before continuing. The goal is to prevent an interrupt from interfering while
	; restoring the final state.  Since the Arduino gave this wait command it monitors halt and 
	; blocks until the Z80 resumes.
    HALT 			; Arduino can watch and sync up with the Z80 halt line
    jp mainloop 	; done - back for next transfer command

;-----------------------------------------------------
; Read/Write to the Stack Pointer
command_SetStack: 
;-----------------------------------------------------
	READ_PAIR_WITH_HALT h,l 
 	ld sp,hl
    halt  					; synchronization with Arduino
    jp mainloop          	
	
;------------------------------------------------------
; Command: Upload Code and Execute
; Input from Arduino: 
;   1 Byte  : Transfer size (B) 
;   2 Bytes : Target execution address (DE)
;   N Bytes : Payload (256 bytes)
;------------------------------------------------------
command_UploadAndExec:
    halt
    in b,(c)                    ; B = Transfer size (0 means 256 bytes)
    READ_PAIR_WITH_HALT d,e  
    
    ld h, d  
    ld l, e             
    
.uploadCodeLoop:
    halt                        ; Synch Arduino
    ini                         ; (HL) <- (C), B <- B-1, HL <- HL+1
    jp nz, .uploadCodeLoop 
    
    ex de, hl                   ; start address
    ; Payload code must use 'RET' to return back to mainloop
   	ld de, mainloop        		; return address
    push de

    jp (hl) ; Execute the payload!


;------------------------------------------------------
; Command: Poke Single Byte
; Input from Arduino: 
;   2 Bytes : Target RAM address (HL)
;   1 Byte  : Value to write (A)
;------------------------------------------------------
command_Poke:
    READ_PAIR_WITH_HALT h,l
    halt
    in a,(c)                    ; Read the value to POKE from Arduino
    ld (hl), a                  ; Perform the POKE: Write A to RAM address (HL)
    jp mainloop                 ; Return to the primary command loop


;-------------------------------------------------------------------------------------------
; Restore snapshot states & execute stored jump point
; Note: Using the screen as a stack - 1/2 way in the stack is updated with the real one
;		so we have to be careful once the real stack is going!
command_RestoreGameAndExecute: 
;-------------------------------------------------------------------------------------------

	;-------------------------------------------------------------------------------------------
	; Setup - Copy code to screen memory, as we'll be switching ROMs later.
	; After the ROM swap, we lose this sna ROM code in exchange for the stock ROM,
	; so the launch code must now run (JP <GAME_ADDRESS>) from screen RAM.
	LD HL,relocate
	LD DE,SCREEN_START 
	LD BC, relocateEnd - relocate
	LDIR  
	;-------------------------------------------------------------------------------------------
	
	;-------------------------------------------------------------------------------------------
 	; Restore 'I'
	READ_ACC_WITH_HALT
	ld	i,a
	;-------------------------------------------------------------------------------------------
	
	;-------------------------------------------------------------------------------------------
	; (Data from file, byte order is now in reverse)
	; -- Restore Alternate Registers HL',DE',BC',AF' --
	ld c,$1f  				 ; Just use C above for LDIR copy, setup again for pair read 
	READ_PAIR_WITH_HALT L,H  ; future HL' 
	READ_PAIR_WITH_HALT e,d  ; future DE'
	READ_ACC_WITH_HALT		 ; C'
	ld c,a
	READ_ACC_WITH_HALT		 ; B'
	ld b,a					 ; future BC'
	exx						 ; Alternates registers restored
	; registers are free again, just AF' left to restore
	ld c,$1f  				 ; setup for pair read
	READ_PAIR_WITH_HALT e,d  ; read AF' - saving flags last
	push de					 ; store future AF'
	pop af					 ; Restore future AF'
	ex	af,af'				 ; Alternate AF' restored
	;-------------------------------------------------------------------------------------------

	;-------------------------------------------------------------------------------------------
	; Restore IY,IX	
	ld c,$1f  				  ; setup again for pair read 
	READ_PAIR_WITH_HALT e,d;  ; read IY
	LD IYL, e  
	LD IYH, d  

	READ_PAIR_WITH_HALT e,d;  ; read IX
	LD IXL, e  
	LD IXH, d  

	;------------------------------------------------------------------------

	;------------------------------------------------------------------------
	; Restore IFF
	READ_ACC_WITH_HALT		; reads the IFF flag states
	jp RestoreEI_IFFState	; jump used - avoiding stack use in general
RestoreEI_IFFStateComplete:
	;------------------------------------------------------------------------

	;------------------------------------------------------------------------
	; Restore R (Refresh) register.
    ; Note: Execution drift prevents perfect restoration. 
	; This is generally harmless, though games using R for randomness may see minor variations.

    READ_ACC_WITH_HALT      ; Read saved R value from snapshot
    ld r, a                 ; Update R register
	;------------------------------------------------------------------------

	;-----------------------------------------------
	;
	; *******************************
	; Restore Program's Stack Pointer
	; *******************************
	READ_PAIR_WITH_HALT l, h      ; stack pointer
	ld sp, hl   				  

	; Going for a more general purpose way - now passing in PC rather than 
	; using the SNA format and get the PC from the stack.  
	; This will also allow the other .Z80 snapshot to work from here.
	READ_PAIR_WITH_HALT l, h  ; PC
	ld (SCREEN_START + (JumpInstruction - relocate) + 1), hl

	;-----------------------------------------------

	;------------------------------------------------------------------------
	READ_PAIR_WITH_HALT l,h  	; restore HL
	;------------------------------------------------------------------------

	;------------------------------------------------------------------------
	READ_ACC_WITH_HALT  		; gets value of IM into reg-A
	JP RestoreInterruptMode 
RestoreInterruptModeComplete:
	;------------------------------------------------------------------------

	;------------------------------------------------------------------------
	READ_ACC_WITH_HALT   		; Border Colour
	AND %00000111		 		; Only the lower 3 bits are used (0-7)
	out ($fe),a			 		; set border
	;------------------------------------------------------------------------

	;------------------------------------------------------------------------
	; Restore DE 
 	READ_PAIR_WITH_HALT e, d   	; Restore DE directly 

	; Restore BC - !!! we are now resource-poor !!! 
	; NOTE: BC restored late as possible to avoid trashing register C
	READ_ACC_WITH_HALT			; C
	ld c,a
	READ_ACC_WITH_HALT			; B
	ld b,a
	;------------------------------------------------------------------------

	; *************************************************
	; *** We are now extremely resource-constrained ***
	; *************************************************

	;------------------------------------------------------------------------
	; Restore AF using only register A and SP.
	READ_ACC_WITH_HALT       ; Load original F (flags) into A

	push af                  ; Save F_original (A) and current flags (F) to stack
	inc sp                   ; Skip the current_flags byte (SP now points to F_original)
	pop af                   ; F = F_original (from stack), A = garbage (ignored)
	dec sp                   ; Restore SP to its original position
	READ_ACC_WITH_HALT       ; Load original A (accumulator) - AF is now fully restored

	JP L16D4	; path to start game!
;-----------------------------------------------------------------------	

;-----------------------------------------------------------------------    
; RELOCATE SECTION - ROM swap code
; Games need the original Spectrum ROM, but we can't execute ROM code during ROM swap
; so we copy this small routine to screen memory before swapping ROMs.
; This 3-byte section runs from screen memory after switching over to stock rom 
;-----------------------------------------------------------------------    
relocate:  			; I've found ways to reduce this - now at 3 bytes.
JumpInstruction:     
    jp 0000h 		; Jump to restored program (address patched above)
TempStack:        	; Temporary stack space (2 bytes)
relocateEnd:
;-----------------------------------------------------------------------	

;-----------------------------------------------------------------------	
; RESTORE INTERRUPT MODE - Helper for command_Execute
;-----------------------------------------------------------------------	
RestoreInterruptMode:
    cp 0
    jr z, setIM0
    cp 1
    jr z, setIM1
setIM2:
    IM 2
    jp RestoreInterruptModeComplete  ; used only to avoid stack use
setIM1:
	; IM1 uses the Spectrum's default interrupt handler at $0038 (simple RET).
    IM 1
    jp RestoreInterruptModeComplete  ; jp used to avoid stack
setIM0:
    IM 0
    jp RestoreInterruptModeComplete  ; jp used to avoid stack
;------------------------------------------------------------------------

;------------------------------------------------------------------------
; RestoreEI_IFFState
; 	Sets: 'EI' - Enable Interrupt, flip-flop (IFF) 
; 	IN: A, enable = bit 2 set
;	NOTE: JP back not RET as subroutine calls due to the one-level stack constraint
RestoreEI_IFFState:
	AND	%00000100   		 			; get bit 2
	jp	z,RestoreEI_IFFStateComplete  	; disabled - skip 'EI'
	EI
	jp RestoreEI_IFFStateComplete		 ; avoiding stack based calls
;------------------------------------------------------------------------

; GET_KEY - Reading Keyboard Ports
; A zero in one of the five lowest bits means that the corresponding key is pressed.
; Returns A with Key, 0 for none
GET_KEY:    LD      HL, KEY_TABLE    
            LD      D, $FE          ; 1st Port to read
KEY_LOOP: 	
			LD      A, D            
	        IN      A, ($FE)        ; Read key state
            LD      E, $01          ; Bitmask for key check
            LD      B, $05          ; 5 bits (keys) in each row
CheckKey:   RRCA                    ; 
            JR      NC, KEY_PRESSED 	; key down (bit checked is zero)
            INC     HL              ; next lookup
			SLA     E         		; move test mask
            DJNZ    CheckKey        
            RLC     D               ; next port row to read ($FD,$FB...)
            JR      C, KEY_LOOP
KEY_PRESSED: 
			LD      A, (HL)         ; get char value from table          
            JP 		GET_KEY_RET                  
; ----------------------------------------------
KEY_TABLE:	; Key row mapping  		; $6649
			defb $01,"ZXCV"		 	; $01=shift	
			defb "ASDFG"
			defb "QWERT"
			defb "12345"
			defb "09876"
			defb "POIUY"  
			defb $0D,"LKJH"     	; $0D=enter
			defb $20,$02,"MNB"  	; $20=space, $02=sym shft
			defb $0					; tables end marker

;------------------------------------------------------------------------

; -------------------------------------------------------------------------
	IF $ > $04AA
	.ERROR "CODE OVERLAPS"
	ENDIF
; -------------------------------------------------------------------------

ORG $04AA  ; *** KEEP THIS 24 bytes long to match the stock ROM ***

; Exit mechanism – the Arduino signals a jump to L04AA in SNA ROM,
; initiating the path back to the game.

; When the this stock ROM swaps in, it overrides the idle loop, restores the 
; registers, and returns execution to the game.
; (Technically, from the game's perspective we are still inside the first NMI)

; Safeguards: The CPU may fetch in the middle of an instruction during the ROM
; swap. If the displacement byte comes from the new ROM (which contains NOPs),
; a "JR -2" becomes "JR 0" (effectively a two-cycle slow NOP).

; unused stock rom location - ROM SWAP LOCATION
L04AA: 
	;----------------------------------------------------------------
	Jr .restoreInGameState
	;----------------------------------------------------------------
.restoreInGameStateCompletedWithEI:  ; jp return point - avoid stack usage
.ContinueGameIdle: jr .ContinueGameIdle   ; ROM sync, swapping back to stock
	NOP ; 2nd rom -> 'EI'
	NOP ; 2nd rom -> 'RET'
	;----------------------------------------------------------------
; stock rom location with 18 bytes of unused space - ROM SWAP LOCATION
L04B0:  
	;----------------------------------------------------------------
.restoreInGameStateCompletedWithDI: 
.ContinueGameIdle2: Jr .ContinueGameIdle2   ; ROM sync, swapping back to stock
	NOP ; 2nd rom -> 'RET'
	;----------------------------------------------------------------
	NOP
	NOP
	NOP
	NOP
	NOP
	NOP
	nop
	nop
	nop
	nop
	nop
	nop
	nop
	nop
	nop     ;  L04AA section must be 24 bytes
;------------------------------------------------------------------------

	IF $ > ($04AA + 24)
	.ERROR "CODE OVERLAPS"
	ENDIF

;------------------------------------------------------------------------
.restoreInGameState: 
;------------------------------------------------------------------------
 
	halt 
    in a, ($1f) 	    ;   sp_hi
	ld h,a			
	halt 
    in a, ($1f)         ;   sp_lo
	ld l,a			
    ; NOTE ABOUT ABOVE SP READ: Future-proofing things in case I need a full stack during the pause menu (this SP part currently does nothing; HL is overwritten shortly after).
    ; But for now, this works as I can safely borrow 2 bytes from the stack in any register without needing to park stack space elsewhere.
    ; (IngameHook_SaveState plays nice and keeps the stack safe while entering the pause menu)

	pop de   ; Borrow 2 bytes from the stack - keeping them safe in DE

	halt 
    in a, ($1f) 
	ld b,a			; B
	halt 
    in a, ($1f) 
	ld c,a			; C

	halt 
    in a, ($1f) 	
	ld h,a			; H
	halt 
    in a, ($1f) 
	ld l,a			; L

	halt 
    in a, ($1f) 
	ld i,a			; I

	halt 
    in a, ($1f) 	
	ld ixh,a			; IXH
	halt 
    in a, ($1f) 
	ld ixl,a			; IXL

	halt 
    in a, ($1f) 	
	ld iyh,a			; IYH
	halt 
    in a, ($1f) 
	ld iyl,a			; IYL

    ; -----------------------------
    ; SWAPPING TO RESTORE SPARE REGS
    ex   af,af'
    exx

    halt
    in   a,($1F)  	; B'
    ld   b,a
    halt
    in   a,($1F)	; C'
	ld   c,a  

    halt
    in   a,($1F)	; 'flag
    ld   e,a
	push de
    pop  af			; 'f saved

    halt
    in   a,($1F)	; D'
    ld   d,a
	halt
    in   a,($1F)	; E'
    ld   e,a
    halt
    in   a,($1F)	; H'
    ld   h,a
    halt
    in   a,($1F)	; L'
	ld   l,a

	halt
    in   a,($1F)	; A'

    exx
    ex   af,af'
    ; -----------------------------

	halt
    in a, ($1f)   	 ; IFF2
	bit 2,a			 ; same bit as SNA format
	jr  z,.disablePath
	; -------------------------------------------------------
	; Enable Maskable Interrupts Path
	halt
    in a, ($1f)   ; F
	push af
	pop af 

	push de  ;  give the borrowed 2 bytes back

	halt 
	in a, ($1f) 
	ld d,a			; D
	halt 
    in a, ($1f) 
	ld e,a			; E

	halt
    in a, ($1f)   			 ; A 

	jp .restoreInGameStateCompletedWithEI
	; -------------------------------------------------------

.disablePath:
	; -------------------------------------------------------
	; Disable Maskable Interrupts Path
	halt 
    in a, ($1f)   ; F
	push af
	pop af 

	push de		;  give the borrowed 2 bytes back

	halt 
	in a, ($1f) 
	ld d,a			; D
	halt 
    in a, ($1f) 
	ld e,a			; E

	halt 
    in a, ($1f)   			 ; A - now we have 'AF'

	jp .restoreInGameStateCompletedWithDI
	; -------------------------------------------------------


;------------------------------------------------------------------------


;------------------------------------------------------------------------
; Ingame NMI hook - save game state
.IngameHook_SaveState:

	; Our Arduino sync requires HALT + NMI. Since the pause menu uses recursive
	; NMIs, the CPU's IFF2 is overwritten (losing the game's interrupt state). 
	; We must keep IFF2 and when done manually restore IFF (call EI or DI) to resume the game.

	; Here we use OUTs to save registers and minimize stack usage.
	out  (0x1F), a			; A
	halt					; Nano triggers a NMI to release halt (this processs will use stack)

	ld   a,b				; B
	out  (0x1F), a
	halt
	ld   a,c				; C
	out  (0x1F), a
	halt

	ld   a,d				; D
	out  (0x1F), a
	halt
	ld   a,e				; E
	out  (0x1F), a
	halt

	ld   a,h				; H
	out  (0x1F), a
	halt
	ld   a,l				; L
	out  (0x1F), a
	halt

	; SP Capture - not needed (future proofing)
	ld hl, 0   
	add hl, sp 
	ld   a,h				; SP-hi
	out  (0x1F), a
	halt
	ld   a,l				; SP-low
	out  (0x1F), a
	halt

	ld   a,i				; i
	out  (0x1F), a
	halt

	; no point doing R

	ld   a,i                ; IFF2 state is copied to the parity flag
	jp   po, .WasOff        ; IFF2 OFF (interrupt enable flip-flop)
.WasOn:
	ld   a, %00000100       ; Bit 2 for IFF2 (SNA file format)
	out  (0x1F), a          ;
	halt					; Sync with Arduino
	di                      ; Disable interrupts (Explicit intent, NMI does handle it)
	jr   .SendRegs
.WasOff:
	ld   a, 0               ; Clear bit 2  (SNA file format)
	out  (0x1F), a          ;
	halt					; Sync

.SendRegs:

	; --------------------------------------------------
	pop de	 ; Borrow 2 bytes from the stack (It's the RET address as the NMI hardware pushed it )
	; --------------------------------------------------
	push af  ; Stack trick to get the flag reg!
    pop bc  
	; --------------------------------------------------
	ld   a,c                ; flag reg (from C)
    out  (0x1F), a
    halt

	ld   a,ixh				; IXH
	out  (0x1F), a
	halt
	ld   a,ixl				; IXL
	out  (0x1F), a
	halt

	ld   a,iyh				; IYH
	out  (0x1F), a
	halt
	ld   a,iyl				; IYL
	out  (0x1F), a
	halt

    ; -----------------------------
    ; SWAPPING TO RESTORE SPARE REGS
    ex   af,af'
    exx
	out  (0x1F), a			; a'
	halt

	ld   a,b				; B'
	out  (0x1F), a
	halt
	ld   a,c				; C'
	out  (0x1F), a
	halt

	push af		
	pop bc
	ld   a,c				; F'
	out  (0x1F), a
	halt

	ld   a,d				; D'
	out  (0x1F), a
	halt
	ld   a,e				; E'
	out  (0x1F), a
	halt

	ld   a,h				; H'
	out  (0x1F), a
	halt
	ld   a,l				; L'
	out  (0x1F), a
	halt

    exx
    ex   af,af'
    ; -----------------------------

	push de  ; DE holds SP - Restore as we borrowed 2 bytes off the stack

	;--------------------------------------------------------
	; Mute the AY-3-8912 sound chip (128K Spectrum)
	; register select - port $FFFD 
    LD   BC, $FFFD         
    LD   A, 7             ; Register 7 = mixer/enable
    OUT  (C), A           
	; register write - port $BFFD
    LD   B, $BF           
    LD   A, $FF           ; disable tone + noise on A/B/C
    OUT  (C), A            

    ; NOTE :  SEE HOW THIS GOES MAY NEED TO PUT THINGS BACK FOR AY-3 (SOME MUSIC MAY NOTE LIKE IT)

	;--------------------------------------------------------

    jp mainloop         

;------------------------------------------------------------------------


; Receive Data Transfer from Arduino (32x7 bytes with 256 stride)
; Used to draw a full line of text
command_Copy32x7WithFixedStride: 
;  ini: [HL]:=port[BC], HL:=HL+1, B:=B-1, Z is set if BC == 0
;------------------------------------------------------
	READ_PAIR_WITH_HALT h,l	; HL = Destination address
    LD DE, 256-32           ; 32*8bytes (screen third) - 32bytes (line to draw)
    REPT 7                  ; font chars are 7pixels
    REPT 32					; transfer x32 bytes [total:640 t-states]
	halt					; [4]
	ini						; [16] 
	ENDM
    ADD HL, DE              ; ypos+=1 (interlaced display per third)
	ENDM
  JP mainloop 			; done - back for next transfer command



;-----------------------------------------------------------------------
; CLEAR RAM 48KB - 273,725 T-states / 3,500,000 = 0.0782
; +0.08 seconds (will be a bit more due to contended memory)
;-----------------------------------------------------------------------
Command_ClearAllRam: 
        LD IX, 0        
        ADD IX, SP               
        ld hl, 0                 
      	ld sp,0              ; Wraps to 0x10000 (first PUSH writes at 0xFFFE)	
        ld b, 0              ; wraps so 256 times
clr:    REPT 96
        	push hl  		 ; 11 * 96 * 256
        ENDM
        djnz clr      		 ; (256 * 13) - (13-8)
        ld sp, ix                

		jp mainloop 


;-----------------------------------------------------------------------
; CLEAR SCREEN ATTRIBUTES - 768 bytes of attribute memory.
;-----------------------------------------------------------------------
Command_ClearScreenAttributes:
    LD IX, 0        
    ADD IX, SP     
        
    ld hl, 0    
    ld sp, SCREEN_ATTRIBUTES_START + SCREEN_ATTRIBUTES_SIZE  
    ld b, 6   ; 768 / 2 (push) / 6 = 64
        
clr_attr_loop:
    REPT 64
    	push hl
    ENDM        
    djnz clr_attr_loop   

 	ld sp, ix     
    jp mainloop 

; ----------------------------------------------------------------
; !!! FOR CODE STARTUP ONLY !!!
ClearScreenAttributes_ForStartup_StackAbused:
    ld hl, 0    
    ld sp, SCREEN_ATTRIBUTES_START + SCREEN_ATTRIBUTES_SIZE  
    ld b, 6   ; 768 / 2 (push) / 6 = 64
.clr_attr_loop:
    REPT 64
    	push hl
    ENDM        
    djnz .clr_attr_loop   
	ld SP,0xFFFF  ; nothings using it yet

    jp return_ClearScreenAttributes_ForStartup_StackAbused

;-----------------------------------------------------------------------

;-------------------------------------------------------------------------
; CLEAR SCREEN - 192*32 bytes of attribute memory. 6,144 bitmap pixel data
; DOES NOT CLEAR THE COLOUR ATTRIBUTES
;--------------------------------------------------------------------------
Command_ClearBitmapScreen:
    LD IX, 0        
    ADD IX, SP     
        
    ld hl, 0    
    ld sp, SCREEN_END + 1
    ld b, 48   ; 6144 / (64 x 2 push) 
        
clr_bitmap_loop:
    REPT 64
    	push hl
    ENDM        
    djnz clr_bitmap_loop   

 	ld sp, ix     
    jp mainloop 

;-----------------------------------------------------------------------
; PLAY CLICK SOUND
Command_PlayClick:
        ld      a,$10          ; set speaker bit (border black)
        ld      b,6            ; no# of toggles
.clickloop:
        xor     $10            ; toggle speaker (moving in/out)
        out     ($FE),a         

        ld      e,20           ; delay
.clickdelay:
        dec     e
        jr      nz,.clickdelay

        djnz    .clickloop      ; next speaker toggle
        jp mainloop 


	
; =======================================================================
; PORT 0x7FFD - ZX SPECTRUM 128K PAGING REGISTER
; =======================================================================
; Bits 0-2 : RAM Bank Select (0-7) mapped to Slot 3 (0xC000-0xFFFF)
; Bit  3   : Screen Select   (0 = RAM 5 Normal, 1 = RAM 7 Shadow)
; Bit  4   : ROM Select      (0 = ROM 0 128k Editor, 1 = ROM 1 48k BASIC)
; Bit  5   : Paging Lock     (1 = Lock machine into 48k mode until RESET)
; Bits 6-7 : Unused          (Should always be 0)
;
; System Variable copy: 0x5B5C <- we can ignore not using system
; =======================================================================

;--------------------------------------------------------
; Detect 128K memory paging (port $7FFD)
; Returns: A = 0   -> no paging (48K)
;          A = 1 -> paging works (128K)
;
; Port 0x7FFD: [7:Unused][6:Unused][5:Lock][4:ROM][3:Screen][2:RAM_B2][1:RAM_B1][0:RAM_B0]
;--------------------------------------------------------
Detect128K:
    LD   HL, $C000        ; Base of the paging window ($C000–$FFFF)
    LD   BC, $7FFD        ; BC = 128K paging port

    LD   A, $00           ; Bank 0, normal screen, ROM 0, paging unlocked
    OUT  (C), A
    LD   E, (HL)          ; E = original byte in bank 0
    LD   (HL), $55        ; Marker for bank 0

    LD   A, $07           ; Bank 7, normal screen, ROM 0, paging unlocked
    OUT  (C), A
    LD   D, (HL)          ; D = original byte in bank 7 (or $55 if banks alias)
    LD   (HL), $AA        ; Marker for bank 7

    LD   A, $00         ; bank 0
    OUT  (C), A
    LD   A, $55   
    CP   (HL)
    JR   NZ, no_paging

    ; Independent banks confirmed: restore both original bytes.
    LD   (HL), E          ; Restore bank 0

    LD   A, $07            
    OUT  (C), A
    LD   (HL), D          ; Restore bank 7

    LD   A, $00
    OUT  (C), A           ; leave on bank 0
    LD   A, 1             ;
    jp Detect128K_RET     ; A=1 (128k)

no_paging:
    ; here with bank 0 in use
    LD   (HL), E          ; Restore bank 0
    XOR  A                
    jp Detect128K_RET     ; A=0 (48K)

; -------------------------------------------------------------------------
	IF $ > $16D4
	.ERROR "CODE OVERLAPS"
	ENDIF
; -------------------------------------------------------------------------	

; -------------------------------------------------------------------------
; *** ROM SWAP - GAME STARTUP ***
;
; The stock ROM ends just before the screen memory at 0x4000.
; L16D4: This area contains 7 unused bytes in the stock ROM that we mirror here.
; We use it to safely return to the game code.
; (Earlier versions without this technique required a precise wait 
;  on the Arduino side to synchronize after HALT/NMI.)
;
; Arduino process:
; - The Arduino sends a "JP 0x04AD" command. 
; - The Arduino then waits briefly to allow the Z80 enter the idle loop.
; - The Arduino switches back to the STOCK ROM.
;   The stock ROM does not contain the idle loop: it will POP the game registers and use
;   RET (not RETN) to exit the NMI so we control interrupt restoration.
;
; Note:
; The other stock ROM patches address L16D4 to execute "JP $3FFF".
; ROM byte ($3FFF) which is 0x3C (INC A). After INC A the CPU continues into 
; RAM at $4000 where our game launch code (JP <GAME_START_ADDR>) is.
; -------------------------------------------------------------------------

ORG $16D4       ; Must match stock ROM's 7 bytes here (this code will be swapped out)
L16D4:  
	; --------------------------------------------------------------------
	; **** idel loop - mirror rom will break us out of this with nops ****
	dec a  								; cancel out the mirrored ROM’s INC A
	.idleGameStart: jr .idleGameStart   ; Idle loop
	; -------------------------------------------------------------------- 
	nop
	nop
	nop  ; mirror rom does a "JP $3fff" here
	nop

;-------------------------------------------------------------------------


; =====================================================================
;
; LOCATION : 0x2000
;
; ZX SPECTRUM 48K IN-DEPTH STACKLESS MEMORY DIAGNOSTIC + AUDIO ALERTS
; Target: Diagnostic ROM (Origin 0x2000)
; Constraints: STRICTLY ZERO MEMORY / STACK USAGE (REGISTERS ONLY)
;
; Note: Jumped to at startup via a hardware switch on ROM address line A13
;       (+5V for TEST MODE mapping to 0x2000, or normal pass-through for 0x0000)
;
; =====================================================================

; ==============================================================================
; ZX SPECTRUM 48K IN-DEPTH STACKLESS MEMORY DIAGNOSTIC + AUDIO ALERTS!
; Target: Diagnostic ROM (Origin 0x2000)
;
; DIAGNOSTIC BORDER OUTPUT READOUT:
; ------------------------------------------------------------------------------
;
; >>> DATA BITS / CHIP ISOLATION (8 Border Bars, Top-to-Bottom, MSB D7 -> D0):
;     - RED BAR   = Faulty Bit
;     - GREEN BAR = Good Bit
;
; >>> BOTTOM-OF-SCREEN FLASH (Region + Phase ID):
;     The strip flashes N times = failed test phase number.
;     Flash colour shows which region/component failed:
;         - YELLOW  = Lower RAM data failure ($4000–$7FFF)
;         - WHITE   = Upper RAM data failure ($8000–$FFFF)
;         - BLUE    = Lower address mux/decoder fault (IC3/4 or IC23-26)
;         - MAGENTA = Upper address mux/decoder fault
;
;     Phase-to-flash-count lookup table: (All tests cover 48K RAM range $4000–$FFFF)
;     +-------+---------------------------------------------+--------------------+
;     | Flash | Test Phase                                  | RAM Region Checked |
;     +-------+---------------------------------------------+--------------------+
;     |   1   | Write 0x00               (Ascending)        | Full 48K           |
;     |   2   | Verify 0x00, Write 0xFF  (Ascending)        | Full 48K           |
;     |   3   | Verify 0xFF, Write 0x55  (Descending)       | Full 48K           |
;     |   4   | Verify 0x55, Write 0xAA  (Ascending)        | Full 48K           |
;     |   5   | Verify 0xAA, Write Low Addr Byte (L) (Desc) | Full 48K           |
;     |   6   | Verify L,    Write High Addr Byte (H)(Asc)  | Full 48K           |
;     |   7   | Verify H                 (Descending)       | Full 48K           |
;     |   8   | Checkerboard      (Even=55, Odd=AA, Asc)    | Full 48K           |
;     |   9   | Inverse Checkerboard (Even=AA, Odd=55, Asc) | Full 48K           |
;     |  10   | Walking 1s Data Bus      (Ascending)        | Full 48K           |
;     |  11   | Walking 0s Data Bus      (Ascending)        | Full 48K           |
;     |  12   | DRAM Refresh Retention Decay                | Full 48K           |
;     |  13   | Address Walking A0–A7    (MUX IC3/4)        | Full 48K           |
;     |  14   | Address Walking A8–A15   (High Decoders)    | Full 48K           |
;     |  15   | 16K Block / Boundary Test (IC23–IC26)       | Boundary Check     |
;     +-------+---------------------------------------------+--------------------+
;;
; HARDWARE DATA BIT TO IC CHIP MATRIX:
; ------------------------------------------------------------------------------
; Data Bit | Lower RAM (16K Contended) | Upper RAM (32K Uncontended)
; ---------+---------------------------+----------------------------
;    D7    |            IC13           |            IC22
;    D6    |            IC12           |            IC21
;    D5    |            IC11           |            IC20
;    D4    |            IC10           |            IC19
;    D3    |            IC9            |            IC18
;    D2    |            IC8            |            IC17
;    D1    |            IC7            |            IC16
;    D0    |            IC6            |            IC15
; ==============================================================================

; Example: Test 3 failed with bad Upper RAM (shows 3 white flashes),
;          Bars show two bits D7 and D0 faulty in RED (so upper D7=IC22 & D0=IC15 )
; +------------------------------------------------------------------+
; |                        TOP BORDER  (BLACK)                       |
; +----------------+--------------------------------+----------------+
; |                |                                |                |
; |   D7  [RED]    |                                |   D7  [RED]    |
; |   D6  [GREEN]  |                                |   D6  [GREEN]  |
; |   D5  [GREEN]  |                                |   D5  [GREEN]  |
; |   D4  [GREEN]  |         SCREEN                 |   D4  [GREEN]  |
; |   D3  [GREEN]  |                                |   D3  [GREEN]  |
; |   D2  [GREEN]  |                                |   D2  [GREEN]  |
; |   D1  [GREEN]  |                                |   D1  [GREEN]  |
; |   D0  [RED]    |                                |   D0  [RED]    |
; |                |                                |                |
; +----------------+--------------------------------+----------------+
; |               BOTTOM BORDER  [WHITE]  (UPPER RAM)                |
; |               >>>  FLASHES  3  TIMES  <<<                        |
; +------------------------------------------------------------------+


; *********************************************************************
ORG 0x2000
; *********************************************************************

INIT_IM:    
    ; Setup IM 2 to point to ROM table (0x2100)
    LD A, 0x21          ; High byte of our vector table (0x2100)
    LD I, A
    IM 2
    DI
    JP MAIN_INIT

; *********************************************************************

ORG 0x2100          ; The Vector Table at 0x2100
DEFS 257, 0x22      ; 257 bytes of 0x22.  (When IM 2 fires we jump to 0x2222)

; *********************************************************************

; Interrupt handler - 0x2222
ORG 0x2222      
INT_HANDLER:
    JP DRAW_BARS_WAKEUP

; *********************************************************************


MAIN_INIT:
    ; --------------------------------------------------------------------------
    ; PHASE 1: Write 0x00
    ; --------------------------------------------------------------------------
    LD C, 1
    LD D, 0x00
    LD HL, 0x4000
P1_LOOP:
    ld a,l
    AND %00000100
    OUT (0xFE), a

    LD (HL), D
    INC HL
    LD A, H
    OR L
    JR NZ, P1_LOOP

P1_TONE:
    LD B, 40
    LD DE, 100
    LD C, 6
    LD IX, P2_START
    JP PLAY_TONE

P2_START:
    ; --------------------------------------------------------------------------
    ; PHASE 2: Verify 0x00, Write 0xFF
    ; --------------------------------------------------------------------------
    LD C, 2
    LD D, 0x00
    LD HL, 0x4000
P2_LOOP:
    ld a,l
    AND %00000001
    OUT (0xFE), a

    LD A, (HL)
    CP D
    JP NZ, TEST_FAILED
    LD (HL), 0xFF
    INC HL
    LD A, H
    OR L
    JR NZ, P2_LOOP

P2_TONE:
    LD B, 40
    LD DE, 100
    LD C, 5
    LD IX, P3_START
    JP PLAY_TONE

P3_START:
    ; --------------------------------------------------------------------------
    ; PHASE 3: Verify 0xFF, Write 0x55
    ; --------------------------------------------------------------------------
    LD C, 3
    LD D, 0xFF
    LD HL, 0xFFFF
P3_LOOP:
    ld a,l
    AND %00000100
    OUT (0xFE), a

    LD A, (HL)
    CP D
    JP NZ, TEST_FAILED
    LD (HL), 0x55
    DEC HL
    LD A, H
    CP 0x3F
    JR NZ, P3_LOOP

P3_TONE:
    LD B, 40
    LD DE, 100
    LD C, 3
    LD IX, P4_START
    JP PLAY_TONE

P4_START:
    ; --------------------------------------------------------------------------
    ; PHASE 4: Verify 0x55, Write 0xAA
    ; --------------------------------------------------------------------------
    LD C, 4
    LD D, 0x55
    LD HL, 0x4000
P4_LOOP:
    ld a,l
    AND %00000001
    OUT (0xFE), a

    LD A, (HL)
    CP D
    JP NZ, TEST_FAILED
    LD (HL), 0xAA
    INC HL
    LD A, H
    OR L
    JR NZ, P4_LOOP

P4_TONE:
    LD B, 40
    LD DE, 100
    LD C, 6
    LD IX, P5_START
    JP PLAY_TONE

P5_START:
    ; --------------------------------------------------------------------------
    ; PHASE 5: Verify 0xAA, Write Low Address Byte (L)
    ; --------------------------------------------------------------------------
    LD C, 5
    LD D, 0xAA
    LD HL, 0xFFFF
P5_LOOP:
    ld a,l
    AND %00000100
    OUT (0xFE), a

    LD A, (HL)
    CP D
    JP NZ, TEST_FAILED
    LD (HL), L
    DEC HL
    LD A, H
    CP 0x3F
    JR NZ, P5_LOOP

P5_TONE:
    LD B, 40
    LD DE, 100
    LD C, 5
    LD IX, P6_START
    JP PLAY_TONE

P6_START:
    ; --------------------------------------------------------------------------
    ; PHASE 6: Verify L, Write High Address Byte (H)
    ; --------------------------------------------------------------------------
    LD C, 6
    LD HL, 0x4000
P6_LOOP:
    ld a,l
    AND %00000001
    OUT (0xFE), a

    LD D, L
    LD A, (HL)
    CP D
    JP NZ, TEST_FAILED
    LD (HL), H
    INC HL
    LD A, H
    OR L
    JR NZ, P6_LOOP

P6_TONE:
    LD B, 40
    LD DE, 100
    LD C, 3
    LD IX, P7_START
    JP PLAY_TONE

P7_START:
    ; --------------------------------------------------------------------------
    ; PHASE 7: Verify H
    ; --------------------------------------------------------------------------
    LD C, 7
    LD HL, 0xFFFF
P7_LOOP:
    ld a,l
    AND %00000100
    OUT (0xFE), a

    LD D, H
    LD A, (HL)
    CP D
    JP NZ, TEST_FAILED
    DEC HL
    LD A, H
    CP 0x3F
    JR NZ, P7_LOOP

P7_TONE:
    LD B, 40
    LD DE, 100
    LD C, 7
    LD IX, P8_START
    JP PLAY_TONE

P8_START:
    ; --------------------------------------------------------------------------
    ; PHASE 8: Checkerboard (Even=55, Odd=AA)
    ; --------------------------------------------------------------------------
    LD C, 8
    LD HL, 0x4000
P8_WR_LOOP:
    ld a,l
    AND %00000001
    OUT (0xFE), a

    BIT 0, L
    JR NZ, P8_WR_ODD
    LD (HL), 0x55
    JR P8_WR_NEXT
P8_WR_ODD:
    LD (HL), 0xAA
P8_WR_NEXT:
    INC HL
    LD A, H
    OR L
    JR NZ, P8_WR_LOOP

    LD HL, 0x4000
P8_RD_LOOP:
    ld a,l
    AND %00000100
    OUT (0xFE), a

    BIT 0, L
    JR NZ, P8_RD_ODD
    LD D, 0x55
    JR P8_RD_CHK
P8_RD_ODD:
    LD D, 0xAA
P8_RD_CHK:
    LD A, (HL)
    CP D
    JP NZ, TEST_FAILED
    INC HL
    LD A, H
    OR L
    JR NZ, P8_RD_LOOP

P8_TONE:
    LD B, 40
    LD DE, 100
    LD C, 6
    LD IX, P9_START
    JP PLAY_TONE

P9_START:
    ; --------------------------------------------------------------------------
    ; PHASE 9: Inverse Checkerboard (Even=AA, Odd=55)
    ; --------------------------------------------------------------------------
    LD C, 9
    LD HL, 0x4000
P9_WR_LOOP:
    ld a,l
    AND %00000001
    OUT (0xFE), a

    BIT 0, L
    JR NZ, P9_WR_ODD
    LD (HL), 0xAA
    JR P9_WR_NEXT
P9_WR_ODD:
    LD (HL), 0x55
P9_WR_NEXT:
    INC HL
    LD A, H
    OR L
    JR NZ, P9_WR_LOOP

    LD HL, 0x4000
P9_RD_LOOP:
    ld a,l
    AND %00000001
    OUT (0xFE), a

    BIT 0, L
    JR NZ, P9_RD_ODD
    LD D, 0xAA
    JR P9_RD_CHK
P9_RD_ODD:
    LD D, 0x55
P9_RD_CHK:
    LD A, (HL)
    CP D
    JP NZ, TEST_FAILED
    INC HL
    LD A, H
    OR L
    JR NZ, P9_RD_LOOP

P9_TONE:
    LD B, 40
    LD DE, 100
    LD C, 5
    LD IX, P10_START
    JP PLAY_TONE

P10_START:
    ; --------------------------------------------------------------------------
    ; PHASE 10: Walking 1s Data Bus Test
    ; --------------------------------------------------------------------------
    LD C, 10
    LD HL, 0x4000
P10_ADDR_LOOP:
    LD B, 8
    LD D, 0x01
P10_BIT_LOOP:
    ld a,l
    AND %00000100
    OUT (0xFE), a

    LD (HL), D
    LD A, (HL)
    CP D
    JP NZ, TEST_FAILED
    SLA D
    DJNZ P10_BIT_LOOP
    INC HL
    LD A, H
    OR L
    JR NZ, P10_ADDR_LOOP

P10_TONE:
    LD B, 40
    LD DE, 100
    LD C, 3
    LD IX, P11_START
    JP PLAY_TONE

P11_START:
    ; --------------------------------------------------------------------------
    ; PHASE 11: Walking 0s Data Bus Test
    ; --------------------------------------------------------------------------
    LD C, 11
    LD HL, 0x4000
P11_ADDR_LOOP:
    LD B, 8
    LD D, 0xFE
P11_BIT_LOOP:
    ld a,l
    AND %00000001
    OUT (0xFE), a

    LD (HL), D
    LD A, (HL)
    CP D
    JP NZ, TEST_FAILED
    RLC D
    DJNZ P11_BIT_LOOP
    INC HL
    LD A, H
    OR L
    JR NZ, P11_ADDR_LOOP

P11_TONE:
    LD B, 40
    LD DE, 100
    LD C, 6
    LD IX, P12_START
    JP PLAY_TONE

P12_START:
    ; --------------------------------------------------------------------------
    ; PHASE 12: DRAM Refresh Retention Decay Test
    ; --------------------------------------------------------------------------
    LD C, 12
    LD HL, 0x4000
P12_WR_LOOP:
    ld a,l
    AND %00000100
    OUT (0xFE), a

    LD A, H
    XOR L
    LD (HL), A
    INC HL
    LD A, H
    OR L
    JR NZ, P12_WR_LOOP

    ; --- REFRESH DELAY ---
    LD B, 10
P12_DELAY_OUTER:
    LD IX, 0xFFFF
P12_DEL2:
    ld a,IXl
    AND %00000100
    OUT (0xFE), a
    DEC IX
    LD A, IXH
    OR IXL
    JR NZ, P12_DEL2
    DJNZ P12_DELAY_OUTER

    ; Verify pattern
    LD HL, 0x4000
P12_RD_LOOP:
    ld a,l
    AND %00000100
    OUT (0xFE), a

    LD A, H
    XOR L
    LD D, A          ; Expected value in D
    LD A, (HL)       ; Actual value read in A
    CP D
    JP NZ, TEST_FAILED ; Triggers TEST_FAILED with correct Actual in A, Expected in D
    INC HL
    LD A, H
    OR L
    JR NZ, P12_RD_LOOP

P12_TONE:
    LD B, 40
    LD DE, 100
    LD C, 7
    LD IX, P13_START
    JP PLAY_TONE

; ==========================================================================
; PHASE 13: Address-line walking, A0-A7 (tests IC3/IC4 mux paths)
; ==========================================================================
P13_START:
    LD C, 13
    LD E, 0                  ; bit index 0..7
P13_NEXT_BIT:
    LD D, 1
    LD A, E
    OR A
    JR Z, P13_MASK_OK
P13_SHIFT:
    SLA D
    DEC A
    JR NZ, P13_SHIFT
P13_MASK_OK:

    LD HL, 0x4000
P13_WR_LOOP:
    ld a,l
    AND %00000001
    OUT (0xFE), a

    LD A, L
    AND D
    JR Z, P13_WR_55
    LD A, 0xAA
    JR P13_WR_STORE
P13_WR_55:
    LD A, 0x55
P13_WR_STORE:
    LD (HL), A
    INC HL
    LD A, H
    OR L
    JR NZ, P13_WR_LOOP

    LD HL, 0x4000
P13_RD_LOOP:
    ld a,l
    AND %00000001
    OUT (0xFE), a

    LD A, L
    AND D
    JR Z, P13_RD_55
    LD A, 0xAA
    JR P13_RD_CHK
P13_RD_55:
    LD A, 0x55
P13_RD_CHK:
    LD B, A
    LD A, (HL)
    CP B
    JR NZ, P13_FAIL
    INC HL
    LD A, H
    OR L
    JR NZ, P13_RD_LOOP

    INC E
    LD A, E
    CP 8
    JR NZ, P13_NEXT_BIT

    LD B, 40
    LD DE, 100
    LD C, 6
    LD IX, P14_START
    JP PLAY_TONE

P13_FAIL:
    LD B, D                  ; B = failed address bit mask
    LD C, 13
    JP ADDR_FAILED


; ==========================================================================
; PHASE 14: Address-line walking, A8-A15 (mux + decoder high bits)
; ==========================================================================
P14_START:
    LD C, 14
    LD E, 0                  ; bit index 0..7 => A8..A15
P14_NEXT_BIT:
    LD D, 1
    LD A, E
    OR A
    JR Z, P14_MASK_OK
P14_SHIFT:
    SLA D
    DEC A
    JR NZ, P14_SHIFT
P14_MASK_OK:

    LD HL, 0x4000
P14_WR_LOOP:
    ld a,l
    AND %00000100
    OUT (0xFE), a

    LD A, H
    AND D
    JR Z, P14_WR_55
    LD A, 0xAA
    JR P14_WR_STORE
P14_WR_55:
    LD A, 0x55
P14_WR_STORE:
    LD (HL), A
    INC HL
    LD A, H
    OR L
    JR NZ, P14_WR_LOOP

    LD HL, 0x4000
P14_RD_LOOP:
    ld a,l
    AND %00000100
    OUT (0xFE), a

    LD A, H
    AND D
    JR Z, P14_RD_55
    LD A, 0xAA
    JR P14_RD_CHK
P14_RD_55:
    LD A, 0x55
P14_RD_CHK:
    LD B, A
    LD A, (HL)
    CP B
    JR NZ, P14_FAIL
    INC HL
    LD A, H
    OR L
    JR NZ, P14_RD_LOOP

    INC E
    LD A, E
    CP 8
    JR NZ, P14_NEXT_BIT

    LD B, 40
    LD DE, 100
    LD C, 5
    LD IX, P15_START
    JP PLAY_TONE

P14_FAIL:
    LD B, D                  ; B = failed high-address bit mask
    LD C, 14
    JP ADDR_FAILED


; ==========================================================================
; PHASE 15: 16K block / decoder boundary test (IC23-IC26)
; ==========================================================================
P15_START:
    LD C, 15
    LD A, 0 
    OUT (0xFE), a

    LD HL, 0x4000
    LD (HL), 0x55
    LD HL, 0x8000
    LD (HL), 0xAA
    LD HL, 0xC000
    LD (HL), 0x33

    LD HL, 0x4000
    LD A, (HL)
    CP 0x55
    JR NZ, P15_FAIL
    LD HL, 0x8000
    LD A, (HL)
    CP 0xAA
    JR NZ, P15_FAIL
    LD HL, 0xC000
    LD A, (HL)
    CP 0x33
    JR NZ, P15_FAIL

    LD HL, 0x7FFF
    LD (HL), 0x11
    LD HL, 0x8000
    LD (HL), 0x22

    LD HL, 0x7FFF
    LD A, (HL)
    CP 0x11
    JR NZ, P15_FAIL
    LD HL, 0x8000
    LD A, (HL)
    CP 0x22
    JR NZ, P15_FAIL

    LD B, 40
    LD DE, 100
    LD C, 7
    LD IX, TEST_PASS
    JP PLAY_TONE

P15_FAIL:
    LD B, 0xFF               ; generic decoder / block fault
    LD C, 15
    JP ADDR_FAILED


; ==========================================================================
; TEST PASSED: ALL RAM OK!
; ==========================================================================
TEST_PASS:
    LD HL, 0x4000
    LD DE, 0x1800
CLR_PIX:
    LD (HL), 0x00
    INC HL
    DEC DE
    LD A, D
    OR E
    JR NZ, CLR_PIX

    LD DE, 0x0300
CLR_ATTR:
    LD (HL), 0x00
    INC HL
    DEC DE
    LD A, D
    OR E
    JR NZ, CLR_ATTR

    LD C, 4 
    LD B, 100
    LD DE, 150
    LD IX, JT2
    JP PLAY_TONE
JT2:
    LD B, 80
    LD DE, 150
    LD IX, JT3
    JP PLAY_TONE
JT3:
    LD B, 60
    LD DE, 150
    LD IX, JT4
    JP PLAY_TONE
JT4:
    LD B, 40
    LD DE, 300
    LD IX, PASS_LOCK
    JP PLAY_TONE

PASS_LOCK:
    LD A, 4
    OUT (0xFE), A
    LD IX, 0xB000
PL_DEL1:
    DEC IX
    LD A, IXH
    OR IXL
    JR NZ, PL_DEL1

    LD A, 0
    OUT (0xFE), A
    LD IX, 0x6000
PL_DEL2:
    DEC IX
    LD A, IXH
    OR IXL
    JR NZ, PL_DEL2
    JR PASS_LOCK


; ==========================================================================
; FAILURE HANDLER (STACKLESS / REGISTER ONLY)
; ==========================================================================
TEST_FAILED:
    ; A = Actual read value
    ; D = Expected value
    ; C = Phase ID (1..12)
    
    LD E, A                  ; E = Save Actual value temporarily in E
    LD A, C                  ; A = Phase ID
    CP 13
    JR NC, ADDR_FAILED

    ; Compute bit error mask purely in registers (Actual XOR Expected)
    LD A, E                  ; A = Actual
    XOR D                    ; A = Actual XOR Expected
    LD B, A                  ; B = Error Mask (identifying specific RAM chip D0-D7)
    LD D, C                  ; D = Phase ID (for the flash counter)

    LD A, H
    CP 0x80
    LD A, 6                  ; Yellow = lower RAM
    JR C, SAVE_COLOR
    LD A, 7                  ; White = upper RAM
SAVE_COLOR:
    LD IXH, A
    JR PLAY_BAD_TUNE

ADDR_FAILED:
    LD D, C                  ; D = Phase ID
    LD A, H
    CP 0x80
    LD A, 1                  ; Blue = Lower IC/decoder fault
    JR C, SAVE_COLOR_ADDR
    LD A, 3                  ; Magenta = Upper IC/decoder fault
SAVE_COLOR_ADDR:
    LD IXH, A
    ; fall through to PLAY_BAD_TUNE

PLAY_BAD_TUNE:
    EXX
    LD C, 2                  ; Red border
    LD H, 40
    LD L, 30
BAD_TUNE_OUTER:
    LD B, H
    LD DE, 40
BAD_TUNE_INNER:
    LD A, C
    OR 0x10
    OUT (0xFE), A
    LD A, B
BTI_D1:
    DEC A
    JR NZ, BTI_D1
    LD A, C
    AND 0xEF
    OUT (0xFE), A
    LD A, B
BTI_D2:
    DEC A
    JR NZ, BTI_D2
    DEC DE
    LD A, D
    OR E
    JR NZ, BAD_TUNE_INNER

    INC H
    DEC L
    JR NZ, BAD_TUNE_OUTER
    EXX 

    ; Initialise flash state
    LD E, 0                  ; State = ON
    LD IYH, 25               ; Frames ON
    LD IYL, 0                ; Flashes completed

    ; Enable maskable interrupt - we need to wait/sync code with screen.
    ; NMI 2 will release this halt, and it looks like we drop through to DRAW_BARS_WAKEUP,
    ; but really the NMI routine is hard-coded to JP DRAW_BARS_WAKEUP!
    EI
    HALT   

; ==================================================================
; FAILURE DISPLAY (chip isolation bars + bottom-strip phase flash)
; ==================================================================
DRAW_BARS_WAKEUP:
    DI

    XOR A
    OUT (0xFE), A

    LD HL, 700
BAR_SYNC_DELAY:
    DEC HL
    LD A, H
    OR L
    JR NZ, BAR_SYNC_DELAY

    ; Draw the 8 data-bit bars (D7 down to D0)
    LD C, 8                  ; 8 bits = 8 horizontal bars
    LD A, B                  ; A = Error Mask

BARS_BIT_LOOP:
    RLCA                     ; Shift MSB into Carry
    LD IXL, A                ; Save rotated mask state in IXL

    JR C, BAR_FAULTY

BAR_GOOD:
    LD A, 4                  ; GREEN (Good Bit = 0)
    JR BAR_COLOR_SET
BAR_FAULTY:
    LD A, 2                  ; RED (Faulty Bit = 1)

BAR_COLOR_SET:
    OUT (0xFE), A            ; Set border colour for current bit bar

    LD HL, 241/2
BAR_ON_DELAY:
    DEC HL
    LD A, H
    OR L
    JR NZ, BAR_ON_DELAY

    XOR A
    OUT (0xFE), A 
    LD HL, 94/2
BAR_OFF_DELAY:
    DEC HL
    LD A, H
    OR L
    JR NZ, BAR_OFF_DELAY

    LD A, IXL 
    DEC C
    JR NZ, BARS_BIT_LOOP

    ; Bottom strip: phase-ID flash
    LD A, E
    OR A
    JR Z, FLASH_ON
    CP 1
    JR Z, FLASH_OFF
    XOR A
    OUT (0xFE), A
    JR FLASH_STATE_DONE

FLASH_ON:
    LD A, IXH 
    OUT (0xFE), A
    JR FLASH_STATE_DONE

FLASH_OFF:
    XOR A
    OUT (0xFE), A

FLASH_STATE_DONE:
    DEC IYH
    JR NZ, FRAME_DONE

    LD A, E
    OR A
    JR Z, WAS_ON
    CP 1
    JR Z, WAS_OFF

    LD E, 0
    LD IYH, 25
    LD IYL, 0
    JR FRAME_DONE

WAS_ON:
    INC IYL
    LD A, IYL
    CP D
    JR Z, ALL_FLASHES_DONE

    LD E, 1
    LD IYH, 15
    JR FRAME_DONE

ALL_FLASHES_DONE:
    LD E, 2
    LD IYH, 60
    JR FRAME_DONE

WAS_OFF:
    LD E, 0
    LD IYH, 25

FRAME_DONE:
    EI
    HALT  
    ; NMI routine (0x2222) is hard-coded to JP DRAW_BARS_WAKEUP
    JP DRAW_BARS_WAKEUP  ; NOT NEEDED


; ==========================================================================
; STACKLESS AUDIO SUBROUTINE
; ==========================================================================
PLAY_TONE:
PT_LOOP:
    LD A, C
    OR 0x10                  ; Set Beeper bit 4 high
    OUT (0xFE), A
    LD A, B
PT_DEL1:
    DEC A
    JR NZ, PT_DEL1

    LD A, C
    AND 0xEF                 ; Set Beeper bit 4 low
    OUT (0xFE), A
    LD A, B
PT_DEL2:
    DEC A
    JR NZ, PT_DEL2

    DEC DE
    LD A, D
    OR E
    JR NZ, PT_LOOP

    JP (IX)                  ; Stackless Return


;-------------------------------------------------------------------------
; END OF RAM TEST SECTION
;-------------------------------------------------------------------------
	IF $ > $2800
	.ERROR "CODE OVERLAPS"
	ENDIF
;-------------------------------------------------------------------------







; =============================================================
; ZX Spectrum 48K PSG Player (AY-3-8910) - streamed from the Arduino
; =============================================================
; HOW IT WORKS
;   * The Arduino reads the .PSG file and keeps a 256 byte circular buffer
;     (PSG_BUF) topped up.  It only ever sends WHOLE PSG frames, so the ISR
;     never has to cope with running dry half way through a frame.
;   * The 50Hz interrupt (IM 2) plays ONE frame from the buffer, sets
;     psg_frame, and returns WITHOUT 'EI'.  Interrupts therefore stay off.
;   * The main loop spins (interrupts ON) waiting for psg_frame.  Because the
;     ISR leaves interrupts off, the exchange with the Arduino that follows
;     (HALT / NMI as usual) can never be hit by a maskable interrupt.
;   * Exchange, once per frame (Z80 -> Arduino -> Z80):
;         OUT tail      Z80 read index   -> Arduino works out the free space
;         OUT status    bit0 = ENTER down -> Arduino can quit the player
;         IN  count     0 = nothing, 1..254 = bytes follow, 255 = quit
;         IN  data...   written to the ring (8 bit wrap, INC L)
;
;   Why spin instead of 'EI : HALT' to wait for the interrupt?  The Arduino
;   treats "HALT line low" as "the Z80 wants something".  An idle HALT would
;   look identical to an exchange HALT and it could not tell them apart
;   (it would deadlock if it ever missed the short INT pulse).  With a spin
;   loop the ONLY time HALT goes low is when the Z80 asks for a refill.
;
;   VU METER: three bars (one per AY channel) drawn with screen attributes by
;   the ISR straight after the frame's AY writes, so it is locked to the sound.
;   What a bar shows (see "VU METER" below for the details):
;     tone channel : PITCH (log scale, ~3 cells per octave) x VOLUME
;                    -> melodies / arpeggios move the bar even at constant volume
;     noise only   : VOLUME  (drums / effects spike)
;   Bars jump up instantly, fall at most VU_DECAY/16 of a cell per frame, and
;   leave a dim "ghost" peak for VU_HOLD frames which then clears.
;   Tear-free: the interrupt fires at the start of the frame and the beam
;   doesn't reach the first bar row (screen row 7) until ~27000 T-states later.
;
;   Entered by the Arduino sending the address $2800 as a "command" (same
;   trick as the RAM test at $2000).  Returns to 'mainloop' when told to quit.
; =============================================================

; AY ports (ZX Spectrum 128K ports)
AY_REG  EQU $FFFD       ; select register
AY_DAT  EQU $BFFD       ; write data

; PSG format commands
PSG_EOI     EQU $FF     ; End of interrupt (end frame)
PSG_MULTI   EQU $FE     ; Multi EOI: [0xFE][count]  skip count*4 more frames
PSG_EOM     EQU $FD     ; End of music

; Interrupt vector table page (see ORG $3D00)
PSG_VEC_HI  EQU $3D

; -------------------------------------------------------------
; VU meter
; -------------------------------------------------------------
VU_PITCH      EQU 1         ; 1 = pitch x volume on tone channels, 0 = volume only
VU_COL0       EQU 5         ; first column of bar A
VU_WIDTH      EQU 6         ; cells (attribute bytes) per bar
VU_BOTTOM_ROW EQU 21        ; row of the lowest cell
VU_LEVELS     EQU 15        ; cells per bar
VU_DECAY      EQU 12        ; MAX fall per frame in 1/16 cells (8 = half a cell/frame)
VU_HOLD       EQU 15        ; frames a dim ghost peak stays after the bar fell (50 = 1s)
VU_CELL1      EQU $5800 + VU_BOTTOM_ROW*32 + VU_COL0    ; attr address of bar A cell 1
VU_GREEN      EQU $60       ; bright, paper green  (cells 1-9)
VU_YELLOW     EQU $70       ; bright, paper yellow (cells 10-12)
VU_RED        EQU $50       ; bright, paper red    (cells 13-15)
; ghost = same colour without BRIGHT; empty cells are black.
; NOTE: the bar spacing (8 columns) is hard-coded as 3 x 'ADD A,A' in psg_vu_paint.

; -------------------------------------------------------------
; RAM layout (menu mode only - nothing else lives up here while browsing)
;   $B000  page : AY shadow regs + variables   (AY_SHADOW must be page aligned)
;   $B100  page : 256 byte ring buffer         (PSG_BUF    must be page aligned)
; -------------------------------------------------------------
PSG_RAM       EQU $B000
PSG_BUF       EQU $B100
PSG_BUF_HI    EQU PSG_BUF / 256
AY_SHADOW     EQU PSG_RAM + 0       ; 16 bytes
AY_SHADOW_HI  EQU PSG_RAM / 256
psg_playing   EQU PSG_RAM + 16      ; 0 = paused, 1 = playing
psg_space_prev EQU PSG_RAM + 17     ; SPACE debounce
psg_frame     EQU PSG_RAM + 18      ; ISR set to 1 saying 50Hz tick happened
psg_head      EQU PSG_RAM + 19      ; ring write index  (Arduino fills)
psg_tail      EQU PSG_RAM + 20      ; ring read index   (ISR consumes)
psg_skip      EQU PSG_RAM + 21      ; word: frames still to skip (multi EOI)
psg_saved_sp  EQU PSG_RAM + 23      ; word: SP to restore on exit
psg_vu_level  EQU PSG_RAM + 25      ; 3 bytes: smoothed level, 1/16 cell units (0..240)
psg_vu_ghost  EQU PSG_RAM + 28      ; 3 bytes: ghost peak (cells)
psg_vu_hold   EQU PSG_RAM + 31      ; 3 bytes: frames left before the ghost starts to clear
psg_vu_dbar   EQU PSG_RAM + 34      ; 3 bytes: bar height currently drawn
psg_vu_dghost EQU PSG_RAM + 37      ; 3 bytes: ghost height currently drawn

; -------------------------------------------------------------
ORG $2800
; -------------------------------------------------------------
PSG_PLAY:
    DI
    LD (psg_saved_sp),SP

    LD A,PSG_VEC_HI         ; IM 2 table
    LD I,A
    IM 2

    XOR A
    LD (psg_playing),A
    LD (psg_space_prev),A
    LD (psg_frame),A
    LD (psg_head),A
    LD (psg_tail),A
    LD H,A
    LD L,A
    LD (psg_skip),HL

    CALL psg_ay_reset
    LD A,1
    LD (psg_playing),A

    ; VU meter: clear state 
    LD HL,psg_vu_level
    LD B,9                   ; level, ghost, hold = 9 bytes
psg_vu_clr:
    LD (HL),0
    INC HL
    DJNZ psg_vu_clr
    LD A,$FF                ;  $FF forces update 
    LD (psg_vu_dbar),A
    LD (psg_vu_dbar+1),A
    LD (psg_vu_dbar+2),A
    LD (psg_vu_dghost),A
    LD (psg_vu_dghost+1),A
    LD (psg_vu_dghost+2),A
    CALL psg_vu_update

psg_loop:
    ; Interrupt OFF (ISR left maskable interrupt disabled)
    CALL psg_exchange       
    OR A
    JR NZ,psg_exit          ; Arduino told us to quit

    XOR A
    LD (psg_frame),A
    EI                      ; Allow psg_isr to be called

psg_wait_ISR_tick:
    LD A,(psg_frame)       
    OR A
    JR Z,psg_wait_ISR_tick   ; seeing non zero - ISR tick happened
    JR psg_loop             

psg_exit:
    DI
    CALL psg_ay_reset     
    LD SP,(psg_saved_sp)
    IM 1
    JP mainloop 


; -------------------------------------------------------------
; Arduino exchange (Interrupts MUST be off)
; Ret: A=0 continue, A=1 quit
; -------------------------------------------------------------
psg_exchange:
    LD A,(psg_tail)
    OUT ($1F),A             ; latch: our read index
    HALT                    ; Arduino reads the latch, then NMI

    CALL psg_keys           ; A=status (for key presses like ENTER and SPACE)
    OUT ($1F),A
    HALT                    ; Arduino reads the latch, then NMI

    LD C,$1F
    HALT
    IN B,(C)                ; byte count from Arduino

    LD A,B
    CP $FF                  ; Arduino end of frame marker 'PSG_EOI'
    JR Z,psg_ex_quit
    OR A
    RET Z                   ; 0 bytes: A=0=carry on

    LD A,(psg_head)
    LD L,A
    LD H,PSG_BUF_HI
psg_rx:
    HALT
    IN A,(C)
    LD (HL),A
    INC L                   ; 8 bit wrap = circular buffer for free
    DJNZ psg_rx

    LD A,L
    LD (psg_head),A         ; commit
    XOR A
    RET

psg_ex_quit:
    LD A,1
    RET


; -------------------------------------------------------------
; Keys: SPACE toggles pause  Returns A bit0=ENTER held.
; -------------------------------------------------------------
psg_keys:
    LD BC,$7FFE
    IN A,(C)
    BIT 0,A
    JR NZ,psg_k_released    ; SPACE up

    LD A,(psg_space_prev)
    OR A
    JR NZ,psg_k_enter       ; still held - debounce
    LD A,1
    LD (psg_space_prev),A

    LD A,(psg_playing)
    OR A
    JR Z,psg_k_resume
    XOR A
    LD (psg_playing),A
    CALL psg_ay_mute
    JR psg_k_enter
psg_k_resume:
    CALL psg_ay_unmute
    LD A,1
    LD (psg_playing),A
    JR psg_k_enter

psg_k_released:
    XOR A
    LD (psg_space_prev),A

psg_k_enter:
    LD BC,$BFFE
    IN A,(C)
    CPL
    AND 1
    RET


; -------------------------------------------------------------
; psg_ay_write: B=register (0-15), E=data.  Shadow + hardware.
; -------------------------------------------------------------
psg_ay_write:
    PUSH HL
    LD H,AY_SHADOW_HI
    LD L,B
    LD (HL),E
    POP HL
    ; fall through

psg_ay_write_raw:           ; hardware only
    LD A,B
    LD BC,AY_REG
    OUT (C),A
    LD B,$BF                ; flip to use AY_DAT
    OUT (C),E
    RET

; -------------------------------------------------------------
; Reset AY R0..R13 = 0 (and shadow), mixer R7 = $FF (all off)
; -------------------------------------------------------------
psg_ay_reset:
    LD B,0
psg_ar_loop:
    LD E,0
    PUSH BC
    CALL psg_ay_write
    POP BC
    INC B
    LD A,B
    CP 14
    JR NZ,psg_ar_loop
    LD B,7
    LD E,$FF
    JP psg_ay_write

; Mute: zero R8..R10 (hardware only, shadow keeps song values)
psg_ay_mute:
    LD D,8
psg_am_loop:
    LD B,D
    LD E,0
    CALL psg_ay_write_raw
    INC D
    LD A,D
    CP 11
    JR NZ,psg_am_loop
    RET

; Unmute: restore R8..R10 from shadow
psg_ay_unmute:
    LD D,8
psg_au_loop:
    LD H,AY_SHADOW_HI
    LD L,D
    LD E,(HL)
    LD B,D
    CALL psg_ay_write_raw
    INC D
    LD A,D
    CP 11
    JR NZ,psg_au_loop
    RET


; -------------------------------------------------------------
; **** Deliberately NO 'EI' at the end of ISR return ***
; The ISR's job is to play ONE ring buffer frame at 50Hz.
; This ISR interrupts the Main loop.
; The Main loop talks to the Arduino and will run 'EI' once it sees
; that 'psg_frame' has been set by the ISR.
; -------------------------------------------------------------

psg_isr:
    EX AF,AF'
    EXX

    LD A,1
    LD (psg_frame),A        ; tell the main loop a tick happened

    LD A,(psg_playing)
    OR A
    JR Z,psg_isr_exit       ; paused

    LD HL,(psg_skip)        ; multi-EOI frame skipping
    LD A,H
    OR L
    JR Z,psg_isr_play
    DEC HL
    LD (psg_skip),HL
    JR psg_isr_exit

psg_isr_play:
    LD A,(psg_tail)
    LD L,A
    LD A,(psg_head)
    CP L
    JR Z,psg_isr_exit       ; ring empty (underrun) - hold last sound
    LD H,PSG_BUF_HI

psg_isr_cmd:
    LD A,(HL)
    INC L                   ; 8 bit wrap
    CP PSG_EOI
    JR Z,psg_isr_eoi
    CP PSG_MULTI
    JR Z,psg_isr_multi
    CP PSG_EOM
    JR Z,psg_isr_eoi
    CP 16
    JR NC,psg_isr_badreg    ; only 0..15 are real AY registers
    LD B,A                  ; register
    LD E,(HL)               ; data
    INC L
    CALL psg_ay_write       ; preserves HL
    JR psg_isr_cmd

    ; Running out of flash/RAM on the Arduino side, so doing checks here rather than sanitising data
psg_isr_badreg:
    INC L                   ; just consume it!
    JR psg_isr_cmd

psg_isr_multi:
    LD E,(HL)               ; count
    INC L
    LD A,L
    LD (psg_tail),A
    LD L,E
    LD H,0
    ADD HL,HL               ; x2
    ADD HL,HL               ; x4
    LD (psg_skip),HL
    JR psg_isr_exit

psg_isr_eoi:
    LD A,L
    LD (psg_tail),A

psg_isr_exit:
    CALL psg_vu_update      ; every tick (also while paused/skipping) - update bars!
    EXX
    EX AF,AF'
    RETI                    ; *** NO 'EI' BEFORE ****


; -------------------------------------------------------------
; VU METER - 3 bars using screen attributes.
; *** NOTE: Used by the 50hz ISR ****
; -------------------------------------------------------------
psg_vu_update:
    LD C,0                      ; channel
psg_vu_chan:
    CALL psg_vu_target          ; A=target*16

    ; smooth: instant attack, limited fall
    LD E,A                      ; target
    LD B,0
    LD HL,psg_vu_level
    ADD HL,BC
    LD A,(HL)
    SUB VU_DECAY
    JR NC,psg_vu_dec_ok
    XOR A
psg_vu_dec_ok:
    CP E
    JR NC,psg_vu_keep           ; decayed value above target
    LD A,E                      ; attack: jump to target
psg_vu_keep:
    LD (HL),A
    RRCA
    RRCA
    RRCA
    RRCA
    AND $0F
    LD E,A                      ; E=bar attrib height

    ;  ghost / peak hold -> D
    LD B,0
    LD HL,psg_vu_ghost
    ADD HL,BC
    LD A,(HL)                   ; ghost
    CP E
    JR NC,psg_vu_g_ge           ; ghost >= bar
    LD (HL),E                   ; bar above ghost: ghost follows the bar
    JR psg_vu_g_reload
psg_vu_g_ge:
    JR Z,psg_vu_g_reload        ; equal: peak refreshed
    LD B,0                      ; ghost above bar: hold, then clear
    LD HL,psg_vu_hold
    ADD HL,BC
    LD A,(HL)
    OR A
    JR Z,psg_vu_g_fall
    DEC (HL)                    ; still holding
    JR psg_vu_g_done
psg_vu_g_fall:
    LD B,0
    LD HL,psg_vu_ghost
    ADD HL,BC
    DEC (HL)                    ; clear one cell per frame
    JR psg_vu_g_done
psg_vu_g_reload:
    LD B,0
    LD HL,psg_vu_hold
    ADD HL,BC
    LD (HL),VU_HOLD
psg_vu_g_done:
    LD B,0
    LD HL,psg_vu_ghost
    ADD HL,BC
    LD D,(HL)                   ; D=ghost height

    ; something changed - draw column 
    LD B,0
    LD HL,psg_vu_dbar
    ADD HL,BC
    LD A,(HL)
    CP E
    JR NZ,psg_vu_changed
    LD B,0
    LD HL,psg_vu_dghost
    ADD HL,BC
    LD A,(HL)
    CP D
    JR Z,psg_vu_next            ; nothing to redraw
psg_vu_changed:
    LD B,0
    LD HL,psg_vu_dbar
    ADD HL,BC
    LD (HL),E
    LD B,0
    LD HL,psg_vu_dghost
    ADD HL,BC
    LD (HL),D
    CALL psg_vu_paint           ; C=channel, E=bar, D=ghost

psg_vu_next:
    INC C
    LD A,C
    CP 3
    JP NZ,psg_vu_chan
    RET


; -------------------------------------------------------------
; psg_vu_target: C=channel.  Returns A=target (cellsx16, 0..240).
; Anything audible is at least 1 scrren attribute
; -------------------------------------------------------------
psg_vu_target:
    LD A,(psg_playing)
    OR A
    JR Z,psg_vu_t_zero          ; paused
    LD B,0
    LD HL,psg_vu_masks
    ADD HL,BC
    LD E,(HL)                   ; E = R7 tone|noise disable bits for this channel
    LD H,AY_SHADOW_HI
    LD A,C
    ADD A,8
    LD L,A
    LD A,(HL)                   ; R8 + channel
    LD B,15
    BIT 4,A
    JR NZ,psg_vu_t_env          ; envelope mode: full volume, mixer check differs
    AND $0F
    JR Z,psg_vu_t_zero          ; volume 0
    LD B,A                      ; B = volume 1..15
    LD A,(AY_SHADOW+7)
    LD D,A                      ; D = R7
    AND E
    CP E
    JR Z,psg_vu_t_zero          ; tone and noise both off: silent
    JR psg_vu_t_decide
psg_vu_t_env:
    LD A,(AY_SHADOW+7)
    LD D,A
    AND E
    CP E
    IF VU_PITCH
    JR Z,psg_vu_t_buzz          ; envelope is generating the sound itself
    ELSE
    JR Z,psg_vu_t_vol
    ENDIF
psg_vu_t_decide:                ; B = volume, D = R7, E = mask
    IF VU_PITCH
    LD A,E
    AND 7                       ; this channel's tone-disable bit
    AND D
    JR NZ,psg_vu_t_vol          ; tone disabled (noise only): use volume
    ; ---- tone period -> D:E (12 bit) ----
    LD A,C
    ADD A,A                     ; R(2c) fine, R(2c+1) coarse
    LD L,A
    LD H,AY_SHADOW_HI
    LD E,(HL)
    INC L
    LD A,(HL)
    AND $0F
    LD D,A
    CALL psg_vu_log4            ; A = 4 x log2(T) (0..47)
    JR psg_vu_t_cell

psg_vu_t_buzz:                  ; envelope period R11/R12 as a pitch
    LD HL,AY_SHADOW + 11
    LD E,(HL)
    INC L
    LD D,(HL)
    CALL psg_vu_log4            ; A = 4 x log2(E)
    ADD A,16                    ; envelope cycle ~ a tone of period 16*E
    ; fall through

psg_vu_t_cell:
    CP 48
    JR C,psg_vu_t_inrange
    LD A,47
psg_vu_t_inrange:
    LD L,A
    LD H,0
    LD DE,psg_vu_pitchtab
    ADD HL,DE
    LD D,(HL)                   ; D = pitch cell 1..15
    LD HL,psg_vu_voltab
    LD A,L
    ADD A,B
    LD L,A
    JR NC,psg_vu_t_vnc
    INC H
psg_vu_t_vnc:
    LD B,(HL)                   ; B = volume factor 1..16
    XOR A
psg_vu_t_mul:
    ADD A,D
    DJNZ psg_vu_t_mul           ; A = cell * factor (max 240)
    CP 16
    RET NC
    LD A,16                     ; audible: never less than one cell
    RET
    ENDIF

psg_vu_t_vol:                   ; volume only (1..15 -> 16..240)
    LD A,B
    ADD A,A
    ADD A,A
    ADD A,A
    ADD A,A
    RET
psg_vu_t_zero:
    XOR A
    RET


    IF VU_PITCH
; -------------------------------------------------------------
; psg_vu_log4: D:E = 16 bit value (0 counts as 1).
; Returns A = 4*floor(log2 V) + the next two bits (quarter-octave steps, 0..63).
; -------------------------------------------------------------
psg_vu_log4:
    LD A,D
    OR E
    JR NZ,psg_vu_l_nz
    INC E
psg_vu_l_nz:
    LD H,15                     ; H = floor(log2 V) once normalised
psg_vu_l_norm:
    BIT 7,D
    JR NZ,psg_vu_l_done
    SLA E
    RL D
    DEC H
    JR NZ,psg_vu_l_norm
psg_vu_l_done:
    LD A,D
    RLCA
    RLCA
    RLCA
    AND 3                       ; m = the two bits below the leading one
    LD L,A
    LD A,H
    ADD A,A
    ADD A,A                     ; 4 * p
    ADD A,L
    RET
    ENDIF


; -------------------------------------------------------------
; psg_vu_paint: repaint a whole bar column.
; C = channel, E = bar height (cells), D = ghost height (cells).
; Preserves BC, DE.  Clobbers AF, HL.
; -------------------------------------------------------------
psg_vu_paint:
    PUSH BC
    LD A,C
    ADD A,A
    ADD A,A
    ADD A,A                     ; * 8 columns between bars
    ADD A,VU_CELL1 & $FF
    LD L,A
    LD H,VU_CELL1 / 256
    JR NC,psg_vu_p_nc
    INC H
psg_vu_p_nc:
    LD B,1                      ; B = cell number k (1 = bottom)
psg_vu_p_cell:
    LD A,B                      ; lit colour by height
    CP 10
    LD A,VU_GREEN
    JR C,psg_vu_p_col
    LD A,B
    CP 13
    LD A,VU_YELLOW
    JR C,psg_vu_p_col
    LD A,VU_RED
psg_vu_p_col:
    LD C,A                      ; C = lit colour
    LD A,E
    CP B                        ; bar - k
    LD A,C
    JR NC,psg_vu_p_fill         ; k <= bar: lit
    LD A,D
    CP B                        ; ghost - k
    LD A,C
    JR C,psg_vu_p_off           ; k > ghost: empty
    AND $BF                     ; ghost: same colour, not bright
    JR psg_vu_p_fill
psg_vu_p_off:
    XOR A
psg_vu_p_fill:
    REPT VU_WIDTH - 1
    LD (HL),A
    INC L
    ENDM
    LD (HL),A
    LD A,L
    SUB VU_WIDTH - 1
    LD L,A                      ; back to the left edge of the cell
    LD A,L                      ; next cell up = previous attribute row (-32)
    SUB 32
    LD L,A
    JR NC,psg_vu_p_nb
    DEC H
psg_vu_p_nb:
    INC B
    LD A,B
    CP VU_LEVELS + 1
    JR NZ,psg_vu_p_cell
    POP BC
    RET


; R7 bits that must BOTH be set for a channel to be silent (tone off + noise off)
psg_vu_masks:
    DEFB $09, $12, $24

    IF VU_PITCH
; Pitch->bar cell.  Index f = 4*floor(log2(period)) + the next two bits
; (quarter-octave steps; small f = high pitch).
; Default: ~3 cells per octave from about 55Hz (cell 1, f=43) up to about 1.7kHz
; (cell 15, f=24); lower notes sit on cell 1, higher ones on cell 15.
;   cell = 1 + round((43 - f) * 14 / 19), limited to 1..15
psg_vu_pitchtab:
    DEFB 15,15,15,15,15,15,15,15,15,15,15,15      ; f=0..11
    DEFB 15,15,15,15,15,15,15,15,15,15,15,15      ; f=12..23
    DEFB 15,14,14,13,12,11,11,10,9,8,8,7          ; f=24..35
    DEFB 6,5,5,4,3,2,2,1,1,1,1,1                  ; f=36..47

; Volume (0..15) -> how much of the pitch height is shown (1..16 = 1/16 .. full)
; A square-root curve: quiet notes stay visible instead of vanishing.
psg_vu_voltab:
    DEFB 0,4,6,7,8,9,10,11,12,12,13,14,14,15,15,16 ; (entry 0 not used)
    ENDIF


; *********************************************************************
ORG $3D00               ; The Vector Table at 0x3D00 (gets around speccys floating bus)
DEFS 257,$3E            ; 257 bytes of 0x3E.  (When IM 2 fires we jump to 0x3E3E)
; *********************************************************************
ORG $3E3E               ; Interrupt handler - 0x3E3E
MUSIC_INT_HANDLER:
    JP  psg_isr         ; (NOTE: jumps to ISR that will use RETI)
; *********************************************************************

; ---------------------------------------------------------------
	IF $ > $3fe0
	.ERROR "CODE OVERLAPS"
	ENDIF
;------------------------------------------------------------------------





; ************************************************
; ***  TRAP HIT IF WE SEE RED FLASHING BORDERS ***
; ************************************************
org $3fe0	  		
debug_trap:  		
	SET_BORDER 2

    ld bc, 0xFFFF      ;  about 1/2 second delay
.pause_loop1: 
    dec bc          
    ld a, b       
    or c
    jr nz, .pause_loop1 

	SET_BORDER 0

    ld bc, 0xFFFF    
.pause_loop2:
    dec bc          
    ld a, b       
    or c
    jr nz, .pause_loop2 

	jr debug_trap
;------------------------------------------------------------------------

;------------------------------------------------------------------------
last:
DS  16384 - last	; Fill in rest of rom to get the full 16KB
;------------------------------------------------------------------------


;******************************************************
; todo 
; 1/ Shorten commands i.e. 'GO' to 'G' [DONE] removed now jmp table 
; 2/ Add SCR loading/viewing  [DONE]
; 3/ Add PSG Files - AY Player  
; 4/ Add GIF Files - Gif Viewer/Player
; 5/ reorder incoming snapshot header [DONE]
; 6/ Options to change loading border (off, colour choice)
; 7/ Options to slow down loading, mimic tapes
; 8/ load binary TAP files
; 9/ load TZX files
; 10/ Load Z80 Files  [DONE]
; 11/ Load PNG file
; 12/ Support poke cheats [DONE]
; 13/ Analyse games at load time, add lives + cheats
; 14/ Analyse music players extract, enable for AY on 48k.
; 15/ Compress data/unpack - with the aim of faster load times [DONE]
; 16/ Very simple run-length encoding [DONE]
; 17/ View game screens/scroll and pick one by picutre view (load just sna screen part)
; 18/ Move stack for menu stuff (currently it's using screen mem) [DONE]
; 19/ Relocate stack anywhere in memory [DONE]
; 20/ Launcher code can be relocated depending on game [NOT NEEDED NOW] ... JUST 3BYTES which is now restored
; 21/ Command to upload code and execute [NOT NEEDED]
; 22/ Joystick remapping including 2nd button support [1/2 DONE.. needs config]
; 23/ "O" , "P" keys to scroll a whole menu page or Joy L/R [DONE]
; 24/ Menu navigation sounds [DONE]
; 25/ SlowMo [DONE]
; 26/ RAM Tester [DONE]
;*****************************


; 27-byte SNA Header Example (Reordered by Arduino to aid Z80 register restoration)

;  Arduino's data transmit code loaded by z80
;   sendBytes(&header[SNA_I],  1 + 2 + 2 + 2 + 2);  // I,HL',DE',BC',AF'
;   sendBytes(&header[SNA_IY_LOW], 2 + 2 + 1 + 1);  // IY,IX,IFF2,R
;   sendBytes(&header[SNA_SP_LOW], 2);              // The rest aren't in SNA header sequence...
;   sendBytes(&header[SNA_HL_LOW], 2);
;   sendBytes(&header[SNA_IM_MODE], 1);
;   sendBytes(&header[SNA_BORDER_COLOUR], 1);
;   sendBytes(&header[SNA_DE_LOW], 2);
;   sendBytes(&header[SNA_BC_LOW], 2);
;   sendBytes(&header[SNA_AF_LOW], 2);

; [0 ] I            = 0x3F     	 [1st loaded]   
; [1 ] HL_          = 0x2758   	 [2nd]  
; [3 ] DE_          = 0xB462     [3rd]  
; [5 ] BC_          = 0x3F62     [4th]  
; [7 ] AF_          = 0x12A8     [5th]  
; [15] IY           = 0x5C3A  	 [6th]  
; [17] IX           = 0xDB59     [7th]  
; [19] IFF2         = 0x00       [8th]  
; [20] R            = 0x5F       [9th]  
; [23] SP           = 0x6188     [10th]  
; [9 ] HL           = 0xFC0B     [11th]  
; [25] IM           = 0x01       [12th]  
; [26] BorderColour = 0x00       [13th]  
; [11] DE           = 0x98B2     [14th]  
; [13] BC           = 0x0012     [15th]  
; [21] AF           = 0x4040  	 [16th is loaded last]

; ----------------------------------------------------------------------------------


; usefull ASM tips
; https://github.com/rejunity/zx-racing-the-beam/blob/main/screen_timing.asm

; (64+192+56)*224 = 69888 T-states (One scanline takes 224 T-states)
	; Total per frame: 312 PAL lines*224 = 69888 T-states (48k Speccy) 
	; Vertical Blank: 14336+11637 = 25972 T-states (Uncontended)


; ======================
; ARCHIVED CODE SECTION:
; ======================

; The 1-bit HALT-pulse protocol has been replaced as I've added additional supporting hardware
; to the curcuit design allowing the OUT instruction to be used instead.
;
; The HALT-pulse method is actually quite impressive - it's surprising how well it works.
; It’s probably a bulletproof poor mans out method, since the pulse timing
; makes it far less likely to be affected by interference - as HALT stays active
; long enough to ride through most real-world noise.

; ;------------------------------------------------------
; ; transmit8bitValue - Encodes/transmits using HALT pulses.
; ; A holds 8-bit value to transmit.  It is used to send things
; ; like key presses and byte data to the Arduino.
; ; transmit8bitValue:
; ; ;------------------------------------------------------
; ; 	ld d,8              ; Bit counter
; ;  .bitlooptx:
; ;     bit 7,a             ; Test MSB of A
; ;     HALT
; ;     jr z,.bitEndMarkerDelaytx  ; If 0, skip second HALT
; ;     HALT                 ; Second HALT for '1'
; ;  .bitEndMarkerDelaytx:
; ;     ld e,40              ; Inter-bit delay
; ;  .delayMarkerLooptx:
; ;     dec e
; ;     jr nz,.delayMarkerLooptx
; ;     add a,a              ; Shift left
; ;     dec d
; ;     jr nz,.bitlooptx
; ; 	jp mainloop

;---------------------------------------------------------------------------------
; transmit16bitValue - Encodes/transmits using HALT pulses. It is used to send
; command function addresses to the Arduino.
; 
; HL holds 16-bit value to transmit, x1 HALT = '0' bit, x2 HALTs = '1' bit
; ; transmit16bitValue:  
; ;     ld d,16          		 ; Bit counter
; ; .bitloop:
; ;     bit 7,h
; ;     HALT
; ;     jr z,.bitEndMarkerDelay  ; If bit is '0', skip second HALT
; ;     HALT     	             ; Second HALT for bit '1'
; ; .bitEndMarkerDelay:
; ;     ld e,40   	 	         ; Delay
; ; .delayMarkerLoop:
; ;     dec e
; ;     jr nz,.delayMarkerLoop
; ;     add hl,hl       		 ; Shift HL left
; ;     dec d
; ;     jr nz,.bitloop
; ;     ret


;



; ;------------------------------------------------------
; command_FillVariableEven:  ; Fast memory fill for even byte counts
; ; Input: Buffer end address, fill count/2, fill byte value
; ;------------------------------------------------------
;     LD IX, 0        
;     ADD IX, SP     
;     READ_PAIR_WITH_HALT h,l ; HL = buffer end (fill backwards) 
;     halt                    ; Synchronization 
;     in b,(c)                ; B = number of PUSH operations (count/2)
;     READ_ACC_WITH_HALT      ; A = fill byte
;     LD SP, HL          		; buffer
;     LD H, A                 ; 
;     LD L, A                 ; HL = fill value/pattern
; FillEvenLoop:
;     PUSH HL                   
;     DJNZ FillEvenLoop        
; 	ld SP,IX    
;     jp mainloop                

; ;------------------------------------------------------
; command_FillVariableOdd:  ;  Memory fill for odd byte counts
; ; Input: Buffer end address, (count-1)/2, fill byte value
; ;------------------------------------------------------
;     LD IX, 0        
;     ADD IX, SP 
; 	READ_PAIR_WITH_HALT h,l    ; HL = buffer END address
; 	halt                       ;
; 	in b,(c)                   ; B = number of PUSH operations ((count-1)/2)
; 	halt                       ;
; 	in d,(c)                   ; D = fill byte
; 	dec hl                     ; handle the odd byte
; 	ld (hl), d
; 	ld sp, hl                  ; Set SP to buffer end - 1
; 	ld h, d                   
; 	ld l, d                    ; HL = fill value/pattern
; FillOddLoop:
; 	push hl                 
; 	djnz FillOddLoop        
; 	ld SP,IX   
; 	jp mainloop             




;-----------------------------------------------------------------------
; SCREEN CLEAR - Initialize display memory
;-----------------------------------------------------------------------
; ClearScreen:
; 	SET_BORDER 0
;    	ld a, 0
;     ld hl, SCREEN_START
;     ld de, SCREEN_START+1
;     ld bc, 6144					; Screen bitmap
;     ld (hl), a
;     ldir
;     ld bc, 768-1				; Screen attributes
;     ld (hl), a
;     ldir
;     ret
;-----------------------------------------------------------------------	

;-----------------------------------------------------------------------
; CLEAR RAM 48KB - 273,725 T-states / 3,500,000 = 0.0782
; +0.08 seconds (will be a bit more due to contended memory)
;-----------------------------------------------------------------------
; ClearAllRam: 
;         LD IX, 0        
;         ADD IX, SP               
;         ld hl, 0                 
;         ld sp, 16384 + (48*1024) ; top of RAM (65536)
;         ld b, 0                  ; wraps so 256 times
; clr:    REPT 96
;         push hl           		 ; 11 * 96 * 256
;         ENDM
;         djnz clr          		 ; (256 * 13) - (13-8)
;         ld sp, ix                

; 		jp ClearAllRamRet 
;-----------------------------------------------------------------------	
