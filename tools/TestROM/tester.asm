        DI        
        
        LD SP, DATA    
        LD HL, $4000   
        LD C, $10     ; outer loop
outer_loop:
        LD B, $D8     ; inner loop 
inner_loop:
        POP DE        ; (16*216 so pops 6912 bytes)
        LD (HL), E     
        INC HL        
        LD (HL), D     
        INC HL          
        DJNZ inner_loop 
        DEC C          
        JR NZ, outer_loop
        JR start      

DATA: