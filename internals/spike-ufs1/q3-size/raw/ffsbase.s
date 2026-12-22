         COPY  PDPTOP
         CSECT
* Program text area
         DS    0F
         DC    C'CC370',AL1(1,6,3)
         EXTRN @@CRT0
         ENTRY @@MAIN
@@MAIN   DS    0H
         BALR  15,0
         USING *,15
         L     15,=V(@@CRT0)
         BR    15
         DROP  15
         LTORG
* X-func main prologue
MAIN     PDPPRLG CINDEX=0,FRAME=96,BASER=12,ENTRY=YES
         B     @@FEN0
         LTORG
@@FEN0   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG0    EQU   *
         LR    11,1
         L     10,=A(@@PGT0)
* Function main code
         L     2,0(11)
         LA    3,1000(0,0)
         CR    2,3
         BNH   @@L2
         MVC   88(4,13),=F'1'
         MVC   92(4,13),=F'10'
         LA    1,88(,13)
         L     15,=V(CALLOC)
         BALR  14,15
         MVC   88(4,13),=F'10'
         LA    1,88(,13)
         L     15,=V(MALLOC)
         BALR  14,15
         LR    4,15
         SLR   3,3
         LA    2,10(0,0)
         
*** MEMSET ***
         LR    14,4           => target (s)
         LR    15,2           => length (n)
         SLR   0,0             => source (NULL)
         LR    1,3            fill character
         SLL   1,24            move fill to high byte
         MVCL  14,0            Set target to fill character
         L     2,4(11)
         L     2,0(2)
         MVC   0(10,4),0(2)
         ST    4,88(13)
         LA    1,88(,13)
         L     15,=V(FREE)
         BALR  14,15
@@L2     EQU   *
         L     12,0(,10)
         SLR   15,15
* Function main epilogue
         PDPEPIL
* Function main literal pool
         DS    0F
         LTORG
* Function main page table
         DS    0F
@@PGT0   EQU   *
         DC    A(@@PG0)
         END   @@MAIN
