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
MAIN     PDPPRLG CINDEX=0,FRAME=1544,BASER=12,ENTRY=YES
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
         SLR   15,15
         L     2,0(11)
         LA    3,1000(0,0)
         CR    2,3
         BNH   @@L1
         ST    15,104(13)
         ST    15,144(13)
         ST    15,148(13)
         ST    15,152(13)
         LA    2,104(,13)
         ST    2,88(13)
         LA    2,144(,13)
         ST    2,92(13)
         LA    2,160(,13)
         ST    2,96(13)
         LA    1,88(,13)
         L     15,=V(FFS@MKFS)
         BALR  14,15
@@L1     EQU   *
         L     12,0(,10)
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
