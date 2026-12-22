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
MAIN     PDPPRLG CINDEX=0,FRAME=1696,BASER=12,ENTRY=YES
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
         MVC   1680(4,13),=F'0'
         MVC   1684(4,13),=F'0'
         MVC   1692(4,13),=F'0'
         MVC   1688(4,13),=F'0'
         L     2,0(11)
         LA    3,1000(0,0)
         CR    2,3
         BNH   @@L2
         MVC   1664(4,13),=F'0'
         MVC   1668(4,13),=F'0'
         MVC   1672(4,13),=F'0'
         LA    3,120(,13)
         ST    3,88(13)
         LA    2,1664(,13)
         ST    2,92(13)
         MVC   96(4,13),=F'4'
         LA    1,88(,13)
         L     15,=V(FFS@MOUN)
         BALR  14,15
         O     15,1692(13)
         ST    15,1692(13)
         ST    3,88(13)
         MVC   92(4,13),=F'0'
         MVC   96(4,13),=F'4096'
         LA    2,1680(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@ALLO)
         BALR  14,15
         O     15,1692(13)
         ST    15,1692(13)
         ST    3,88(13)
         MVC   92(4,13),1680(13)
         MVC   96(4,13),1680(13)
         MVC   100(4,13),=F'1024'
         MVC   104(4,13),=F'2048'
         LA    2,1684(,13)
         ST    2,108(13)
         LA    2,1688(,13)
         ST    2,112(13)
         LA    1,88(,13)
         L     15,=V(FFS@REAL)
         BALR  14,15
         O     15,1692(13)
         ST    15,1692(13)
         ST    3,88(13)
         MVC   92(4,13),1680(13)
         MVC   96(4,13),=F'1024'
         LA    2,1692(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@BLKF)
         BALR  14,15
         ST    3,88(13)
         MVC   92(4,13),=F'2'
         MVC   96(4,13),=F'1'
         LA    2,1680(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@VALL)
         BALR  14,15
         O     15,1692(13)
         ST    15,1692(13)
         ST    3,88(13)
         MVC   92(4,13),1680(13)
         MVC   96(4,13),=F'1'
         LA    1,88(,13)
         L     15,=V(FFS@VFRE)
         BALR  14,15
         O     15,1692(13)
         ST    15,1692(13)
         ST    3,88(13)
         MVC   92(4,13),=F'2'
         MVC   96(4,13),=F'0'
         MVC   100(4,13),=F'0'
         LA    4,1536(,13)
         LA    2,1576(,13)
         ST    2,104(13)
         LA    1,88(,13)
         L     15,=V(FFS@BLKP)
         BALR  14,15
         O     15,1692(13)
         ST    15,1692(13)
         ST    3,88(13)
         LA    1,88(,13)
         L     15,=V(FFS@DIRP)
         BALR  14,15
         O     15,1692(13)
         ST    15,1692(13)
         ST    3,88(13)
         MVC   92(4,13),=F'0'
         ST    2,96(13)
         MVC   100(4,13),=F'1'
         LA    1,88(,13)
         L     15,=V(FFS@FRAG)
         BALR  14,15
         ST    3,88(13)
         MVC   92(4,13),=F'2'
         ST    4,96(13)
         MVC   100(4,13),=F'0'
         MVC   104(4,13),=F'4096'
         LA    2,1680(,13)
         ST    2,108(13)
         LA    1,88(,13)
         L     15,=V(FFS@BALL)
         BALR  14,15
         O     15,1692(13)
         ST    15,1692(13)
         ST    3,88(13)
         MVC   92(4,13),=F'2'
         ST    4,96(13)
         LA    1,88(,13)
         L     15,=V(FFS@FREE)
         BALR  14,15
         O     15,1692(13)
         ST    15,1692(13)
         ST    3,88(13)
         LA    1,88(,13)
         L     15,=V(FFS@MEMS)
         BALR  14,15
         O     15,1692(13)
         ST    15,1692(13)
         ST    3,88(13)
         LA    1,88(,13)
         L     15,=V(FFS@SYNC)
         BALR  14,15
         O     15,1692(13)
         ST    15,1692(13)
         ST    3,88(13)
         LA    1,88(,13)
         L     15,=V(FFS@UNMO)
         BALR  14,15
@@L2     EQU   *
         L     12,0(,10)
         L     15,1692(13)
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
