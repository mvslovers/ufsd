         COPY  PDPTOP
         CSECT
* Program text area
         DS    0F
* Function ilog2,F2 prologue
@@F2     PDPPRLG CINDEX=0,FRAME=88,BASER=12,ENTRY=NO
         B     @@FEN0
         LTORG
@@FEN0   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG0    EQU   *
         LR    11,1
         L     10,=A(@@PGT0)
* Function ilog2 code
         L     2,0(11)
         SLR   15,15
         LA    3,1(0,0)
         CLR   2,3
         BNH   @@L6
@@L4     EQU   *
         SRL   2,1
         A     15,=F'1'
         LA    3,1(0,0)
         CLR   2,3
         BH    @@L4
@@L6     EQU   *
         L     12,0(,10)
* Function ilog2 epilogue
         PDPEPIL
* Function ilog2 literal pool
         DS    0F
         LTORG
* Function ilog2 page table
         DS    0F
@@PGT0   EQU   *
         DC    A(@@PG0)
         DS    0F
* Function ispow2,F3 prologue
@@F3     PDPPRLG CINDEX=1,FRAME=88,BASER=12,ENTRY=NO
         B     @@FEN1
         LTORG
@@FEN1   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG1    EQU   *
         LR    11,1
         L     10,=A(@@PGT1)
* Function ispow2 code
         L     3,0(11)
         SLR   15,15
         LTR   3,3
         BE    @@L8
         LR    2,3
         BCTR  2,0
         NR    2,3
         LTR   2,2
         BNE   @@L8
         LA    15,1(0,0)
@@L8     EQU   *
         L     12,0(,10)
* Function ispow2 epilogue
         PDPEPIL
* Function ispow2 literal pool
         DS    0F
         LTORG
* Function ispow2 page table
         DS    0F
@@PGT1   EQU   *
         DC    A(@@PG1)
         DS    0F
* Function cgbytes,F4 prologue
@@F4     PDPPRLG CINDEX=2,FRAME=88,BASER=12,ENTRY=NO
         B     @@FEN2
         LTORG
@@FEN2   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG2    EQU   *
         LR    11,1
         L     10,=A(@@PGT2)
* Function cgbytes code
         L     2,0(11)
         LR    15,2
         SLL   15,2
         AR    15,2
         AR    15,2
         L     2,4(11)
         A     2,=F'7'
         SRL   2,3
         AR    15,2
         L     2,8(11)
         A     2,=F'7'
         SRL   2,3
         AR    15,2
         A     15,=F'168'
* Function cgbytes epilogue
         PDPEPIL
* Function cgbytes literal pool
         DS    0F
         LTORG
* Function cgbytes page table
         DS    0F
@@PGT2   EQU   *
         DC    A(@@PG2)
         DS    0F
* Function initcg,F5 prologue
@@F5     PDPPRLG CINDEX=3,FRAME=176,BASER=12,ENTRY=NO
         B     @@FEN3
         LTORG
@@FEN3   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG3    EQU   *
         LR    11,1
         L     10,=A(@@PGT3)
* Function initcg code
         SLR   2,2
         SLR   3,3
         ST    2,168(13)
         ST    3,4+168(13)
         ST    2,120(13)
         ST    3,4+120(13)
         ST    2,128(13)
         ST    3,4+128(13)
         ST    2,136(13)
         ST    3,4+136(13)
         ST    2,144(13)
         ST    3,4+144(13)
         ST    2,152(13)
         ST    3,4+152(13)
         ST    2,160(13)
         ST    3,4+160(13)
         L     6,16(11)
         L     4,0(11)
         L     7,56(4)
         MVC   112(4,13),=F'0'
         L     3,8(11)
         L     5,188(4)
         MR    2,5
         L     15,36(4)
         SR    15,3
         ST    15,104(13)
         L     2,188(4)
         CLR   2,15
         BNL   @@L11
         ST    2,104(13)
@@L11    EQU   *
         L     12,0(,10)
         L     2,0(11)
         MVC   108(4,13),20(2)
         SLR   3,3
         LR    4,2
         L     2,160(2)
         L     5,16(11)
         
*** MEMSET ***
         LR    14,5           => target (s)
         LR    15,2           => length (n)
         SLR   0,0             => source (NULL)
         LR    1,3            fill character
         SLL   1,24            move fill to high byte
         MVCL  14,0            Set target to fill character
         MVC   4(4,6),=F'590421'
         MVC   12(4,6),8(11)
         MVC   16(2,6),182(4)
         MVC   18(2,6),186(4)
         MVC   20(4,6),104(13)
         MVC   84(4,6),=F'168'
         L     2,180(4)
         SLL   2,2
         A     2,=F'168'
         ST    2,88(6)
         L     2,180(4)
         SLL   2,1
         LR    3,2
         A     3,88(6)
         ST    3,92(6)
         L     2,184(4)
         A     2,=F'7'
         SRL   2,3
         AR    2,3
         ST    2,96(6)
         L     2,188(4)
         A     2,=F'7'
         SRL   2,3
         A     2,96(6)
         ST    2,100(6)
         LR    15,6
         A     15,96(6)
         ST    15,116(13)
         MVC   32(4,6),184(4)
         L     2,8(11)
         LTR   2,2
         BNE   @@L13
         IC    2,0(6,3)
         O     2,=XL4'01'
         STC   2,0(6,3)
         L     3,92(6)
         IC    2,0(6,3)
         O     2,=XL4'02'
         STC   2,0(6,3)
         L     3,92(6)
         IC    2,0(6,3)
         O     2,=XL4'04'
         STC   2,0(6,3)
         L     2,32(6)
         A     2,=F'-3'
         ST    2,32(6)
         MVC   24(4,6),=F'1'
         L     3,156(4)
         A     3,48(4)
         ST    3,112(13)
         BCTR  3,0
         ST    3,168(13)
         L     2,48(4)
         L     4,8(11)
         ST    4,172(13)
         CLR   2,3
         BH    @@L16
         LTR   2,2
         BL    @@L15
         LA    15,1(0,0)
         CLR   2,15
         BE    @@L14
         L     4,168(13)
         L     5,4+168(13)
         SRDL  4,32
         DR    4,2
         ST    4,168(13)
         ST    5,4+168(13)
         B     @@L16
@@L14    EQU   *
         L     12,0(,10)
         L     5,168(13)
         ST    5,172(13)
         B     @@L16
@@L15    EQU   *
         L     12,0(,10)
         LA    15,1(0,0)
         ST    15,172(13)
@@L16    EQU   *
         L     12,0(,10)
         L     2,172(13)
         ST    2,124(13)
         L     4,120(13)
         L     5,4+120(13)
         MR    4,7
         ST    4,120(13)
         ST    5,4+120(13)
         ST    5,112(13)
@@L13    EQU   *
         L     12,0(,10)
         L     5,108(13)
         A     5,112(13)
         LR    2,5
         AR    2,7
         CL    2,104(13)
         BH    @@L34
@@L30    EQU   *
         SLR   15,15
         CLR   15,7
         BNL   @@L36
@@L23    EQU   *
         LR    3,5
         AR    3,15
         LR    4,3
         SRL   4,3
         N     3,=F'7'
         LA    2,1(0,0)
         SLL   2,0(3)
         L     3,116(13)
         IC    3,0(3,4)
         OR    2,3
         L     3,116(13)
         STC   2,0(3,4)
         A     15,=F'1'
         CLR   15,7
         BL    @@L23
@@L36    EQU   *
         L     12,0(,10)
         L     2,28(6)
         A     2,=F'1'
         ST    2,28(6)
         LR    15,5
         L     4,0(11)
         L     4,100(4)
         SLL   15,0(4)
         ST    15,128(13)
         L     2,0(11)
         L     4,172(2)
         SLR   3,3
         ST    3,132(13)
         CLR   4,15
         BH    @@L26
         LTR   4,4
         BL    @@L25
         LA    2,1(0,0)
         CLR   4,2
         BE    @@L24
         L     2,128(13)
         L     3,4+128(13)
         SRDL  2,32
         DR    2,4
         ST    2,128(13)
         ST    3,4+128(13)
         B     @@L26
@@L24    EQU   *
         L     12,0(,10)
         L     3,128(13)
         ST    3,132(13)
         B     @@L26
@@L25    EQU   *
         L     12,0(,10)
         LA    4,1(0,0)
         ST    4,132(13)
@@L26    EQU   *
         L     12,0(,10)
         L     2,132(13)
         SLL   2,1
         A     2,88(6)
         AR    2,6
         LH    3,0(2)
         AH    3,=H'1'
         STH   3,0(2)
         LR    8,5
         L     15,0(11)
         L     15,100(15)
         SLL   8,0(15)
         L     3,0(11)
         L     2,172(3)
         SLR   9,9
         CLR   2,8
         BH    @@L29
         LTR   2,2
         BL    @@L28
         LA    4,1(0,0)
         CLR   2,4
         BE    @@L27
         SRDL  8,32
         DR    8,2
         B     @@L29
@@L27    EQU   *
         L     12,0(,10)
         LR    9,8
         B     @@L29
@@L28    EQU   *
         L     12,0(,10)
         LA    9,1(0,0)
@@L29    EQU   *
         L     12,0(,10)
         LR    2,9
         SLL   2,2
         A     2,84(6)
         AR    2,6
         L     3,0(2)
         A     3,=F'1'
         ST    3,0(2)
         AR    5,7
         LR    2,5
         AR    2,7
         CL    2,104(13)
         BNH   @@L30
@@L34    EQU   *
         L     12,0(,10)
         L     2,8(11)
         SLL   2,4
         A     2,4(11)
         MVC   0(16,2),24(6)
         L     5,0(11)
         L     2,196(5)
         A     2,28(6)
         ST    2,196(5)
         L     2,200(5)
         A     2,32(6)
         ST    2,200(5)
         L     2,192(5)
         A     2,24(6)
         ST    2,192(5)
         L     6,12(11)
         MVC   88(4,13),8(6)
         L     7,8(11)
         ST    7,140(13)
         L     2,136(13)
         L     3,4+136(13)
         L     4,0(11)
         L     4,188(4)
         MR    2,4
         ST    2,136(13)
         ST    3,4+136(13)
         L     2,28(5)
         X     2,=F'-1'
         NR    2,7
         ST    2,148(13)
         L     6,144(13)
         L     7,4+144(13)
         L     15,0(11)
         L     15,24(15)
         MR    6,15
         ST    6,144(13)
         ST    7,4+144(13)
         L     2,148(13)
         AR    2,3
         A     2,12(5)
         L     3,100(5)
         SLL   2,0(3)
         ST    2,92(13)
         MVC   96(4,13),16(11)
         MVC   100(4,13),160(5)
         L     4,12(11)
         L     2,4(4)
         LA    1,88(,13)
         LA    15,0(2)
         BALR  14,15
         LA    2,5(0,0)
         LTR   15,15
         BNE   @@L10
         L     5,12(11)
         MVC   88(4,13),8(5)
         L     6,8(11)
         ST    6,156(13)
         L     2,152(13)
         L     3,4+152(13)
         L     4,0(11)
         L     4,188(4)
         MR    2,4
         ST    2,152(13)
         ST    3,4+152(13)
         L     5,0(11)
         L     2,28(5)
         X     2,=F'-1'
         NR    2,6
         ST    2,164(13)
         L     6,160(13)
         L     7,4+160(13)
         L     15,24(5)
         MR    6,15
         ST    6,160(13)
         ST    7,4+160(13)
         L     2,164(13)
         AR    2,3
         A     2,8(5)
         L     3,100(5)
         SLL   2,0(3)
         ST    2,92(13)
         MVC   96(4,13),20(11)
         MVC   100(4,13),104(5)
         L     4,12(11)
         L     2,4(4)
         LA    1,88(,13)
         LA    15,0(2)
         BALR  14,15
         LA    2,5(0,0)
         LTR   15,15
         BNE   @@L10
         SLR   2,2
@@L10    EQU   *
         L     12,0(,10)
         LR    15,2
* Function initcg epilogue
         PDPEPIL
* Function initcg literal pool
         DS    0F
         LTORG
* Function initcg page table
         DS    0F
@@PGT3   EQU   *
         DC    A(@@PG3)
         DS    0F
* Function mk_fields,F6 prologue
@@F6     PDPPRLG CINDEX=4,FRAME=176,BASER=12,ENTRY=NO
         B     @@FEN4
         LTORG
@@FEN4   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG4    EQU   *
         LR    11,1
         L     10,=A(@@PGT4)
* Function mk_fields code
         SLR   4,4
         SLR   5,5
         ST    4,96(13)
         ST    5,4+96(13)
         ST    4,104(13)
         ST    5,4+104(13)
         ST    4,112(13)
         ST    5,4+112(13)
         ST    4,120(13)
         ST    5,4+120(13)
         ST    4,128(13)
         ST    5,4+128(13)
         ST    4,136(13)
         ST    5,4+136(13)
         ST    4,144(13)
         ST    5,4+144(13)
         ST    4,152(13)
         ST    5,4+152(13)
         ST    4,160(13)
         ST    5,4+160(13)
         ST    4,168(13)
         ST    5,4+168(13)
         L     6,0(11)
         L     8,4(11)
         L     4,4(8)
         L     2,8(8)
         SLR   5,5
         CLR   2,4
         BH    @@L40
         LTR   2,2
         BL    @@L39
         LA    3,1(0,0)
         CLR   2,3
         BE    @@L38
         SRDL  4,32
         DR    4,2
         B     @@L40
@@L38    EQU   *
         L     12,0(,10)
         LR    5,4
         B     @@L40
@@L39    EQU   *
         L     12,0(,10)
         LA    5,1(0,0)
@@L40    EQU   *
         L     12,0(,10)
         LR    7,5
         L     9,8(8)
         SRL   9,9
         MVC   48(4,6),4(8)
         MVC   52(4,6),8(8)
         ST    5,56(6)
         L     3,4(8)
         LCR   2,3
         ST    2,72(6)
         L     3,8(8)
         LCR   2,3
         ST    2,76(6)
         MVC   88(4,13),4(8)
         LA    1,88(,13)
         L     15,=A(@@F2)
         BALR  14,15
         ST    15,80(6)
         MVC   88(4,13),8(8)
         LA    1,88(,13)
         L     15,=A(@@F2)
         BALR  14,15
         ST    15,84(6)
         ST    5,88(13)
         LA    1,88(,13)
         L     15,=A(@@F2)
         BALR  14,15
         ST    15,96(6)
         ST    9,88(13)
         LA    1,88(,13)
         L     15,=A(@@F2)
         BALR  14,15
         ST    15,100(6)
         ST    9,124(6)
         L     2,4(8)
         SRL   2,2
         ST    2,116(6)
         L     2,4(8)
         SRL   2,7
         ST    2,120(6)
         MVC   164(4,6),20(8)
         MVC   168(4,6),24(8)
         MVC   132(4,6),24(8)
         L     4,20(8)
         ST    4,100(13)
         L     2,96(13)
         L     3,4+96(13)
         L     4,24(8)
         MR    2,4
         ST    2,96(13)
         ST    3,4+96(13)
         ST    3,172(6)
         MVC   136(4,6),=F'1'
         MVC   68(4,6),=F'60'
         MVC   64(4,6),=F'0'
         MVC   88(4,6),=F'1'
         MVC   60(4,6),28(8)
         L     2,32(8)
         LR    3,2
         LTR   2,2
         BNE   @@L42
         L     3,4(8)
         SRL   3,2
@@L42    EQU   *
         L     12,0(,10)
         ST    3,92(6)
         MVC   128(4,6),=F'0'
         MVC   1360(4,6),=F'1'
         MVC   1356(4,6),=F'1'
         MVC   1324(4,6),=F'2'
         MVC   1320(4,6),=F'60'
         MVC   1316(4,6),=F'0'
         MVC   1372(4,6),=F'72020'
         MVI   209(6),1
         L     2,52(6)
         A     2,=F'1379'
         L     5,52(6)
         LCR   3,5
         NR    2,3
         ST    2,104(6)
         MVC   28(4,6),=F'-1'
         LR    2,9
         A     2,24(8)
         BCTR  2,0
         ST    2,104(13)
         SLR   2,2
         ST    2,108(13)
         L     3,104(13)
         CLR   9,3
         BH    @@L45
         LA    4,1(0,0)
         CLR   9,4
         BE    @@L43
         L     2,104(13)
         L     3,4+104(13)
         SRDL  2,32
         DR    2,9
         ST    2,104(13)
         ST    3,4+104(13)
         B     @@L45
@@L43    EQU   *
         L     12,0(,10)
         L     3,104(13)
         ST    3,108(13)
@@L45    EQU   *
         L     12,0(,10)
         L     2,108(13)
         AR    2,7
         BCTR  2,0
         ST    2,112(13)
         SLR   4,4
         ST    4,116(13)
         CLR   7,2
         BH    @@L48
         LTR   7,7
         BL    @@L47
         LA    2,1(0,0)
         CLR   7,2
         BE    @@L46
         L     4,112(13)
         L     5,4+112(13)
         SRDL  4,32
         DR    4,7
         ST    4,112(13)
         ST    5,4+112(13)
         B     @@L48
@@L46    EQU   *
         L     12,0(,10)
         L     5,112(13)
         ST    5,116(13)
         B     @@L48
@@L47    EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         ST    2,116(13)
@@L48    EQU   *
         L     12,0(,10)
         L     3,116(13)
         ST    3,124(13)
         L     4,120(13)
         L     5,4+120(13)
         MR    4,7
         ST    4,120(13)
         ST    5,4+120(13)
         ST    5,24(6)
         L     5,8(8)
         A     5,=F'16383'
         ST    5,128(13)
         L     2,8(8)
         SLR   3,3
         ST    3,132(13)
         CLR   2,5
         BH    @@L51
         LTR   2,2
         BL    @@L50
         LA    5,1(0,0)
         CLR   2,5
         BE    @@L49
         L     4,128(13)
         L     5,4+128(13)
         SRDL  4,32
         DR    4,2
         ST    4,128(13)
         ST    5,4+128(13)
         B     @@L51
@@L49    EQU   *
         L     12,0(,10)
         L     5,128(13)
         ST    5,132(13)
         B     @@L51
@@L50    EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         ST    2,132(13)
@@L51    EQU   *
         L     12,0(,10)
         L     2,132(13)
         AR    2,7
         BCTR  2,0
         ST    2,136(13)
         SLR   3,3
         ST    3,140(13)
         CLR   7,2
         BH    @@L54
         LTR   7,7
         BL    @@L53
         LA    5,1(0,0)
         CLR   7,5
         BE    @@L52
         L     2,136(13)
         L     3,4+136(13)
         SRDL  2,32
         DR    2,7
         ST    2,136(13)
         ST    3,4+136(13)
         B     @@L54
@@L52    EQU   *
         L     12,0(,10)
         L     3,136(13)
         ST    3,140(13)
         B     @@L54
@@L53    EQU   *
         L     12,0(,10)
         LA    4,1(0,0)
         ST    4,140(13)
@@L54    EQU   *
         L     12,0(,10)
         L     5,140(13)
         ST    5,148(13)
         L     2,144(13)
         L     3,4+144(13)
         MR    2,7
         ST    2,144(13)
         ST    3,4+144(13)
         ST    3,8(6)
         L     3,8(8)
         A     3,=F'8191'
         ST    3,152(13)
         L     2,8(8)
         SLR   4,4
         ST    4,156(13)
         CLR   2,3
         BH    @@L57
         LTR   2,2
         BL    @@L56
         LA    3,1(0,0)
         CLR   2,3
         BE    @@L55
         L     4,152(13)
         L     5,4+152(13)
         SRDL  4,32
         DR    4,2
         ST    4,152(13)
         ST    5,4+152(13)
         B     @@L57
@@L55    EQU   *
         L     12,0(,10)
         L     5,152(13)
         ST    5,156(13)
         B     @@L57
@@L56    EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         ST    2,156(13)
@@L57    EQU   *
         L     12,0(,10)
         L     2,156(13)
         AR    2,7
         BCTR  2,0
         ST    2,160(13)
         SLR   3,3
         ST    3,164(13)
         CLR   7,2
         BH    @@L60
         LTR   7,7
         BL    @@L59
         LA    5,1(0,0)
         CLR   7,5
         BE    @@L58
         L     2,160(13)
         L     3,4+160(13)
         SRDL  2,32
         DR    2,7
         ST    2,160(13)
         ST    3,4+160(13)
         B     @@L60
@@L58    EQU   *
         L     12,0(,10)
         L     3,160(13)
         ST    3,164(13)
         B     @@L60
@@L59    EQU   *
         L     12,0(,10)
         LA    4,1(0,0)
         ST    4,164(13)
@@L60    EQU   *
         L     12,0(,10)
         L     5,164(13)
         ST    5,172(13)
         L     2,168(13)
         L     3,4+168(13)
         MR    2,7
         ST    2,168(13)
         ST    3,4+168(13)
         L     2,172(13)
         A     2,8(6)
         ST    2,12(6)
         LR    2,7
         A     2,12(6)
         ST    2,16(6)
* Function mk_fields epilogue
         PDPEPIL
* Function mk_fields literal pool
         DS    0F
         LTORG
* Function mk_fields page table
         DS    0F
@@PGT4   EQU   *
         DC    A(@@PG4)
         DS    0F
* Function mk_geometry,F7 prologue
@@F7     PDPPRLG CINDEX=5,FRAME=352,BASER=12,ENTRY=NO
         B     @@FEN5
         LTORG
@@FEN5   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG5    EQU   *
         LR    11,1
         L     10,=A(@@PGT5)
* Function mk_geometry code
         SLR   2,2
         SLR   3,3
         ST    2,128(13)
         ST    3,4+128(13)
         ST    2,136(13)
         ST    3,4+136(13)
         ST    2,144(13)
         ST    3,4+144(13)
         ST    2,152(13)
         ST    3,4+152(13)
         ST    2,160(13)
         ST    3,4+160(13)
         ST    2,168(13)
         ST    3,4+168(13)
         ST    2,176(13)
         ST    3,4+176(13)
         ST    2,184(13)
         ST    3,4+184(13)
         ST    2,192(13)
         ST    3,4+192(13)
         ST    2,200(13)
         ST    3,4+200(13)
         ST    2,208(13)
         ST    3,4+208(13)
         ST    2,216(13)
         ST    3,4+216(13)
         ST    2,224(13)
         ST    3,4+224(13)
         ST    2,232(13)
         ST    3,4+232(13)
         ST    2,240(13)
         ST    3,4+240(13)
         ST    2,248(13)
         ST    3,4+248(13)
         ST    2,256(13)
         ST    3,4+256(13)
         ST    2,264(13)
         ST    3,4+264(13)
         ST    2,272(13)
         ST    3,4+272(13)
         ST    2,280(13)
         ST    3,4+280(13)
         ST    2,288(13)
         ST    3,4+288(13)
         ST    2,296(13)
         ST    3,4+296(13)
         ST    2,304(13)
         ST    3,4+304(13)
         ST    2,312(13)
         ST    3,4+312(13)
         ST    2,320(13)
         ST    3,4+320(13)
         ST    2,328(13)
         ST    3,4+328(13)
         ST    2,336(13)
         ST    3,4+336(13)
         L     3,0(11)
         L     5,56(3)
         MVC   104(4,13),124(3)
         MVC   108(4,13),172(3)
         MVC   112(4,13),120(3)
         MVC   120(4,13),=F'0'
         MVC   344(4,13),120(13)
         LCR   2,5
         L     4,4(11)
         N     2,0(4)
         ST    2,132(13)
         L     2,128(13)
         L     3,4+128(13)
         L     4,104(13)
         MR    2,4
         ST    2,128(13)
         ST    3,4+128(13)
         LR    8,3
         SLR   9,9
         L     2,108(13)
         CLR   2,3
         BH    @@L64
         LTR   2,2
         BL    @@L63
         LA    3,1(0,0)
         CLR   2,3
         BE    @@L62
         SRDL  8,32
         DR    8,2
         B     @@L64
@@L62    EQU   *
         L     12,0(,10)
         LR    9,8
         B     @@L64
@@L63    EQU   *
         L     12,0(,10)
         LA    9,1(0,0)
@@L64    EQU   *
         L     12,0(,10)
         ST    9,116(13)
         LA    15,22(0,0)
         LTR   9,9
         L     14,=A(@@L61)
         BER   14
         L     4,116(13)
         ST    4,140(13)
         L     8,136(13)
         L     9,4+136(13)
         L     2,108(13)
         MR    8,2
         ST    8,136(13)
         ST    9,4+136(13)
         ST    9,144(13)
         SLR   3,3
         ST    3,148(13)
         L     4,104(13)
         CLR   4,9
         BH    @@L68
         LTR   4,4
         BL    @@L67
         LA    9,1(0,0)
         CLR   4,9
         BE    @@L66
         L     2,144(13)
         L     3,4+144(13)
         SRDL  2,32
         DR    2,4
         ST    2,144(13)
         ST    3,4+144(13)
         B     @@L68
@@L66    EQU   *
         L     12,0(,10)
         L     3,144(13)
         ST    3,148(13)
         B     @@L68
@@L67    EQU   *
         L     12,0(,10)
         LA    4,1(0,0)
         ST    4,148(13)
@@L68    EQU   *
         L     12,0(,10)
         LCR   2,5
         L     8,148(13)
         NR    8,2
         ST    8,348(13)
         L     4,116(13)
         L     9,=F'32767'
         CLR   4,9
         BNH   @@L69
         LR    4,9
@@L69    EQU   *
         L     12,0(,10)
         L     3,4(11)
         L     2,16(3)
         LTR   2,2
         BE    @@L70
         L     8,104(13)
         ST    8,156(13)
         L     2,152(13)
         L     3,4+152(13)
         L     8,4(11)
         L     8,16(8)
         MR    2,8
         ST    2,152(13)
         ST    3,4+152(13)
         ST    3,160(13)
         SLR   9,9
         ST    9,164(13)
         L     2,108(13)
         CLR   2,3
         BH    @@L73
         LTR   2,2
         BL    @@L72
         LA    8,1(0,0)
         CLR   2,8
         BE    @@L71
         L     2,160(13)
         L     3,4+160(13)
         SRDL  2,32
         D     2,108(13)
         ST    2,160(13)
         ST    3,4+160(13)
         B     @@L73
@@L71    EQU   *
         L     12,0(,10)
         L     3,160(13)
         ST    3,164(13)
         B     @@L73
@@L72    EQU   *
         L     12,0(,10)
         LA    8,1(0,0)
         ST    8,164(13)
@@L73    EQU   *
         L     12,0(,10)
         L     9,164(13)
         LTR   9,9
         BE    @@L70
         L     2,104(13)
         ST    2,172(13)
         L     8,168(13)
         L     9,4+168(13)
         L     2,4(11)
         L     2,16(2)
         MR    8,2
         ST    8,168(13)
         ST    9,4+168(13)
         ST    9,176(13)
         SLR   3,3
         ST    3,180(13)
         L     8,108(13)
         CLR   8,9
         BH    @@L76
         LTR   8,8
         BL    @@L75
         LA    2,1(0,0)
         CLR   8,2
         BE    @@L74
         L     8,176(13)
         L     9,4+176(13)
         SRDL  8,32
         D     8,108(13)
         ST    8,176(13)
         ST    9,4+176(13)
         B     @@L76
@@L74    EQU   *
         L     12,0(,10)
         L     9,176(13)
         ST    9,180(13)
         B     @@L76
@@L75    EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         ST    2,180(13)
@@L76    EQU   *
         L     12,0(,10)
         L     3,180(13)
         CLR   4,3
         BNH   @@L70
         L     4,104(13)
         ST    4,188(13)
         L     8,184(13)
         L     9,4+184(13)
         L     2,4(11)
         L     2,16(2)
         MR    8,2
         ST    8,184(13)
         ST    9,4+184(13)
         ST    9,192(13)
         SLR   3,3
         ST    3,196(13)
         L     4,108(13)
         CLR   4,9
         BH    @@L79
         LTR   4,4
         BL    @@L78
         LA    9,1(0,0)
         CLR   4,9
         BE    @@L77
         L     2,192(13)
         L     3,4+192(13)
         SRDL  2,32
         DR    2,4
         ST    2,192(13)
         ST    3,4+192(13)
         B     @@L79
@@L77    EQU   *
         L     12,0(,10)
         L     3,192(13)
         ST    3,196(13)
         B     @@L79
@@L78    EQU   *
         L     12,0(,10)
         LA    4,1(0,0)
         ST    4,196(13)
@@L79    EQU   *
         L     12,0(,10)
         L     4,196(13)
@@L70    EQU   *
         L     12,0(,10)
         LTR   4,4
         BE    @@L81
@@L101   EQU   *
         ST    4,204(13)
         L     2,200(13)
         L     3,4+200(13)
         L     8,108(13)
         MR    2,8
         ST    2,200(13)
         ST    3,4+200(13)
         LR    6,3
         SLR   7,7
         L     9,104(13)
         CLR   9,3
         BH    @@L85
         LTR   9,9
         BL    @@L84
         LA    2,1(0,0)
         CLR   9,2
         BE    @@L83
         SRDL  6,32
         DR    6,9
         B     @@L85
@@L83    EQU   *
         L     12,0(,10)
         LR    7,3
         B     @@L85
@@L84    EQU   *
         L     12,0(,10)
         LA    7,1(0,0)
@@L85    EQU   *
         L     12,0(,10)
         ST    7,120(13)
         ST    7,208(13)
         CLR   5,7
         BH    @@L90
         LTR   5,5
         BL    @@L89
         LA    9,1(0,0)
         CLR   5,9
         BE    @@L88
         L     2,208(13)
         L     3,4+208(13)
         SRDL  2,32
         DR    2,5
         ST    2,208(13)
         ST    3,4+208(13)
         B     @@L90
@@L88    EQU   *
         L     12,0(,10)
         SLR   3,3
         ST    3,208(13)
         B     @@L90
@@L89    EQU   *
         L     12,0(,10)
         L     8,208(13)
         SR    8,5
         ST    8,208(13)
@@L90    EQU   *
         L     12,0(,10)
         L     2,208(13)
         LTR   2,2
         BNE   @@L82
         L     9,120(13)
         LTR   9,9
         BE    @@L82
         ST    9,220(13)
         L     8,216(13)
         L     9,4+216(13)
         L     3,4(11)
         L     3,8(3)
         MR    8,3
         ST    8,216(13)
         ST    9,4+216(13)
         L     8,4(11)
         A     9,12(8)
         ST    9,344(13)
         BCTR  9,0
         ST    9,224(13)
         L     3,12(8)
         ST    2,228(13)
         CLR   3,9
         BH    @@L93
         LTR   3,3
         BL    @@L92
         LA    2,1(0,0)
         CLR   3,2
         BE    @@L91
         L     8,224(13)
         L     9,4+224(13)
         SRDL  8,32
         DR    8,3
         ST    8,224(13)
         ST    9,4+224(13)
         B     @@L93
@@L91    EQU   *
         L     12,0(,10)
         L     9,224(13)
         ST    9,228(13)
         B     @@L93
@@L92    EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         ST    2,228(13)
@@L93    EQU   *
         L     12,0(,10)
         L     3,228(13)
         A     3,112(13)
         ST    3,344(13)
         BCTR  3,0
         ST    3,232(13)
         SLR   8,8
         ST    8,236(13)
         L     9,112(13)
         CLR   9,3
         BH    @@L96
         LTR   9,9
         BL    @@L95
         LA    3,1(0,0)
         CLR   9,3
         BE    @@L94
         L     8,232(13)
         L     9,4+232(13)
         SRDL  8,32
         D     8,112(13)
         ST    8,232(13)
         ST    9,4+232(13)
         B     @@L96
@@L94    EQU   *
         L     12,0(,10)
         L     9,232(13)
         ST    9,236(13)
         B     @@L96
@@L95    EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         ST    2,236(13)
@@L96    EQU   *
         L     12,0(,10)
         L     3,236(13)
         ST    3,244(13)
         L     8,240(13)
         L     9,4+240(13)
         L     2,112(13)
         MR    8,2
         ST    8,240(13)
         ST    9,4+240(13)
         ST    9,344(13)
         ST    4,88(13)
         L     3,244(13)
         ST    3,92(13)
         MVC   96(4,13),120(13)
         LA    1,88(,13)
         L     15,=A(@@F4)
         BALR  14,15
         L     8,0(11)
         A     15,52(8)
         BCTR  15,0
         L     9,52(8)
         LCR   2,9
         NR    15,2
         L     2,4(11)
         CL    15,4(2)
         BH    @@L82
         L     3,244(13)
         ST    3,248(13)
         SLR   8,8
         ST    8,252(13)
         L     9,112(13)
         CLR   9,3
         BH    @@L100
         LTR   9,9
         BL    @@L99
         LA    3,1(0,0)
         CLR   9,3
         BE    @@L98
         L     8,248(13)
         L     9,4+248(13)
         SRDL  8,32
         D     8,112(13)
         ST    8,248(13)
         ST    9,4+248(13)
         B     @@L100
@@L98    EQU   *
         L     12,0(,10)
         L     9,248(13)
         ST    9,252(13)
         B     @@L100
@@L99    EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         ST    2,252(13)
@@L100   EQU   *
         L     12,0(,10)
         L     3,252(13)
         ST    3,260(13)
         L     8,256(13)
         L     9,4+256(13)
         MR    8,5
         ST    8,256(13)
         ST    9,4+256(13)
         L     2,260(13)
         L     9,0(11)
         A     2,16(9)
         AR    2,5
         CL    2,120(13)
         BNH   @@L81
@@L82    EQU   *
         L     12,0(,10)
         BCTR  4,0
         LTR   4,4
         BNE   @@L101
@@L81    EQU   *
         L     12,0(,10)
         LA    15,22(0,0)
         LTR   4,4
         BE    @@L61
         L     2,0(11)
         ST    4,180(2)
         MVC   188(4,2),120(13)
         MVC   184(4,2),344(13)
         L     3,344(13)
         ST    3,264(13)
         SLR   6,6
         ST    6,268(13)
         L     7,112(13)
         CLR   7,3
         BH    @@L105
         LTR   7,7
         BL    @@L104
         LA    9,1(0,0)
         CLR   7,9
         BE    @@L103
         L     2,264(13)
         L     3,4+264(13)
         SRDL  2,32
         DR    2,7
         ST    2,264(13)
         ST    3,4+264(13)
         B     @@L105
@@L103   EQU   *
         L     12,0(,10)
         L     3,264(13)
         ST    3,268(13)
         B     @@L105
@@L104   EQU   *
         L     12,0(,10)
         LA    6,1(0,0)
         ST    6,268(13)
@@L105   EQU   *
         L     12,0(,10)
         L     7,268(13)
         ST    7,276(13)
         L     8,272(13)
         L     9,4+272(13)
         MR    8,5
         ST    8,272(13)
         ST    9,4+272(13)
         L     2,276(13)
         L     9,0(11)
         A     2,16(9)
         ST    2,20(9)
         ST    4,88(13)
         MVC   92(4,13),344(13)
         MVC   96(4,13),120(13)
         LA    1,88(,13)
         L     15,=A(@@F4)
         BALR  14,15
         A     15,52(9)
         BCTR  15,0
         L     3,52(9)
         LCR   2,3
         NR    15,2
         ST    15,160(9)
         L     6,116(13)
         AR    6,4
         BCTR  6,0
         ST    6,280(13)
         SLR   6,6
         ST    6,284(13)
         L     7,280(13)
         CLR   4,7
         BH    @@L108
         LTR   4,4
         BL    @@L107
         LA    8,1(0,0)
         CLR   4,8
         BE    @@L106
         L     2,280(13)
         L     3,4+280(13)
         SRDL  2,32
         DR    2,4
         ST    2,280(13)
         ST    3,4+280(13)
         B     @@L108
@@L106   EQU   *
         L     12,0(,10)
         L     3,280(13)
         ST    3,284(13)
         B     @@L108
@@L107   EQU   *
         L     12,0(,10)
         LA    4,1(0,0)
         ST    4,284(13)
@@L108   EQU   *
         L     12,0(,10)
         L     6,284(13)
         LR    4,6
         BCTR  4,0
         ST    4,292(13)
         L     8,288(13)
         L     9,4+288(13)
         L     2,120(13)
         MR    8,2
         ST    8,288(13)
         ST    9,4+288(13)
         L     3,348(13)
         SR    3,9
         LA    7,1(0,0)
         CLR   6,7
         BNH   @@L109
         LR    2,5
         AR    2,5
         L     8,0(11)
         A     2,20(8)
         CLR   2,3
         BNH   @@L109
         LR    6,4
         ST    4,300(13)
         L     2,296(13)
         L     3,4+296(13)
         L     4,120(13)
         MR    2,4
         ST    2,296(13)
         ST    3,4+296(13)
         ST    3,348(13)
@@L109   EQU   *
         L     12,0(,10)
         L     7,0(11)
         ST    6,44(7)
         MVC   36(4,7),348(13)
         L     8,348(13)
         ST    8,308(13)
         L     2,304(13)
         L     3,4+304(13)
         L     4,104(13)
         MR    2,4
         ST    2,304(13)
         ST    3,4+304(13)
         ST    3,312(13)
         SLR   7,7
         ST    7,316(13)
         L     8,108(13)
         CLR   8,3
         BH    @@L112
         LTR   8,8
         BL    @@L111
         LA    2,1(0,0)
         CLR   8,2
         BE    @@L110
         L     8,312(13)
         L     9,4+312(13)
         SRDL  8,32
         D     8,108(13)
         ST    8,312(13)
         ST    9,4+312(13)
         B     @@L112
@@L110   EQU   *
         L     12,0(,10)
         L     9,312(13)
         ST    9,316(13)
         B     @@L112
@@L111   EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         ST    2,316(13)
@@L112   EQU   *
         L     12,0(,10)
         L     4,316(13)
         L     3,0(11)
         ST    4,176(3)
         LR    2,6
         SLL   2,4
         A     2,52(3)
         BCTR  2,0
         L     7,0(11)
         L     7,52(7)
         LCR   3,7
         NR    2,3
         L     8,0(11)
         ST    2,156(8)
         MVC   152(4,8),20(8)
         MVC   108(4,8),72(8)
         MVC   112(4,8),80(8)
         L     2,348(13)
         S     2,8(8)
         L     9,20(8)
         S     9,8(8)
         ST    9,324(13)
         L     8,320(13)
         L     9,4+320(13)
         MR    8,6
         ST    8,320(13)
         ST    9,4+320(13)
         LR    3,2
         SR    3,9
         L     9,0(11)
         L     2,156(9)
         L     9,4(11)
         A     2,4(9)
         BCTR  2,0
         ST    2,328(13)
         L     2,4(9)
         SLR   4,4
         ST    4,332(13)
         L     6,328(13)
         CLR   2,6
         BH    @@L115
         LTR   2,2
         BL    @@L114
         LA    7,1(0,0)
         CLR   2,7
         BE    @@L113
         L     8,328(13)
         L     9,4+328(13)
         SRDL  8,32
         DR    8,2
         ST    8,328(13)
         ST    9,4+328(13)
         B     @@L115
@@L113   EQU   *
         L     12,0(,10)
         L     9,328(13)
         ST    9,332(13)
         B     @@L115
@@L114   EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         ST    2,332(13)
@@L115   EQU   *
         L     12,0(,10)
         L     4,332(13)
         ST    4,340(13)
         L     6,336(13)
         L     7,4+336(13)
         MR    6,5
         ST    6,336(13)
         ST    7,4+336(13)
         LR    2,3
         SR    2,7
         L     7,0(11)
         ST    2,40(7)
         SLR   15,15
@@L61    EQU   *
         L     12,0(,10)
* Function mk_geometry epilogue
         PDPEPIL
* Function mk_geometry literal pool
         DS    0F
         LTORG
* Function mk_geometry page table
         DS    0F
@@PGT5   EQU   *
         DC    A(@@PG5)
         DS    0F
* Function mk_write,F8 prologue
@@F8     PDPPRLG CINDEX=6,FRAME=120,BASER=12,ENTRY=NO
         B     @@FEN6
         LTORG
@@FEN6   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG6    EQU   *
         LR    11,1
         L     10,=A(@@PGT6)
* Function mk_write code
         L     7,0(11)
         SLR   8,8
         MVC   88(4,13),=F'1'
         MVC   92(4,13),156(7)
         LA    1,88(,13)
         L     15,=V(CALLOC)
         BALR  14,15
         LR    9,15
         MVC   88(4,13),=F'1'
         MVC   92(4,13),160(7)
         LA    1,88(,13)
         L     15,=V(CALLOC)
         BALR  14,15
         ST    15,112(13)
         MVC   88(4,13),=F'1'
         MVC   92(4,13),104(7)
         LA    1,88(,13)
         L     15,=V(CALLOC)
         BALR  14,15
         LR    6,15
         LTR   9,9
         BE    @@L119
         L     2,112(13)
         LTR   2,2
         BE    @@L119
         LTR   15,15
         BNE   @@L118
@@L119   EQU   *
         L     12,0(,10)
         LA    8,12(0,0)
         B     @@L120
@@L118   EQU   *
         L     12,0(,10)
         LR    4,15
         LA    5,1380(0,0)
         LR    2,7
         LR    3,5
         MVCL  4,2
         SLR   3,3
         L     2,44(7)
         LTR   2,2
         BNH   @@L120
         LTR   8,8
         BNE   @@L120
@@L124   EQU   *
         ST    7,88(13)
         ST    9,92(13)
         ST    3,96(13)
         MVC   100(4,13),4(11)
         MVC   104(4,13),112(13)
         ST    6,108(13)
         LA    1,88(,13)
         L     15,=A(@@F5)
         BALR  14,15
         LR    8,15
         A     3,=F'1'
         L     2,44(7)
         CLR   2,3
         BNH   @@L120
         LTR   15,15
         BE    @@L124
@@L120   EQU   *
         L     12,0(,10)
         LTR   8,8
         BNE   @@L125
         ST    8,204(7)
         L     3,4(11)
         MVC   88(4,13),8(3)
         L     2,152(7)
         L     3,100(7)
         SLL   2,0(3)
         ST    2,92(13)
         ST    9,96(13)
         MVC   100(4,13),156(7)
         L     3,4(11)
         L     2,4(3)
         LA    1,88(,13)
         LA    15,0(2)
         BALR  14,15
         LTR   15,15
         BE    @@L126
         LA    8,5(0,0)
@@L126   EQU   *
         L     12,0(,10)
         SLR   2,2
         L     3,104(7)
         
*** MEMSET ***
         LR    14,6           => target (s)
         LR    15,3           => length (n)
         SLR   0,0             => source (NULL)
         LR    1,2            fill character
         SLL   1,24            move fill to high byte
         MVCL  14,0            Set target to fill character
         LR    4,6
         LA    5,1380(0,0)
         LR    2,7
         LR    3,5
         MVCL  4,2
         L     2,4(11)
         MVC   88(4,13),8(2)
         MVC   92(4,13),=F'16'
         ST    6,96(13)
         MVC   100(4,13),104(7)
         L     2,4(2)
         LA    1,88(,13)
         LA    15,0(2)
         BALR  14,15
         LTR   15,15
         BE    @@L125
         LA    8,5(0,0)
@@L125   EQU   *
         L     12,0(,10)
         ST    9,88(13)
         LA    1,88(,13)
         L     15,=V(FREE)
         BALR  14,15
         MVC   88(4,13),112(13)
         LA    1,88(,13)
         L     15,=V(FREE)
         BALR  14,15
         ST    6,88(13)
         LA    1,88(,13)
         L     15,=V(FREE)
         BALR  14,15
         LR    15,8
* Function mk_write epilogue
         PDPEPIL
* Function mk_write literal pool
         DS    0F
         LTORG
* Function mk_write page table
         DS    0F
@@PGT6   EQU   *
         DC    A(@@PG6)
         DS    0F
* X-func ffs_mkfs prologue
FFS@MKFS PDPPRLG CINDEX=7,FRAME=96,BASER=12,ENTRY=YES
         B     @@FEN7
         LTORG
@@FEN7   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG7    EQU   *
         LR    11,1
         L     10,=A(@@PGT7)
* Function ffs_mkfs code
         L     3,0(11)
         L     6,8(11)
         MVC   88(4,13),4(3)
         LA    1,88(,13)
         L     15,=A(@@F3)
         BALR  14,15
         LTR   15,15
         BE    @@L132
         MVC   88(4,13),8(3)
         LA    1,88(,13)
         L     15,=A(@@F3)
         BALR  14,15
         LTR   15,15
         BE    @@L132
         L     2,8(3)
         CL    2,4(3)
         BH    @@L132
         LA    7,511(0,0)
         CLR   2,7
         BNH   @@L132
         L     15,4(3)
         L     7,=F'8192'
         CLR   15,7
         BH    @@L132
         LR    4,15
         SLR   5,5
         CLR   2,15
         BH    @@L135
         LTR   2,2
         BL    @@L134
         LA    7,1(0,0)
         CLR   2,7
         BE    @@L133
         SRDL  4,32
         DR    4,2
         B     @@L135
@@L133   EQU   *
         L     12,0(,10)
         LR    5,15
         B     @@L135
@@L134   EQU   *
         L     12,0(,10)
         LA    5,1(0,0)
@@L135   EQU   *
         L     12,0(,10)
         LA    2,8(0,0)
         CLR   5,2
         BH    @@L132
         L     2,20(3)
         LTR   2,2
         BE    @@L132
         L     2,24(3)
         LTR   2,2
         BE    @@L132
         L     2,12(3)
         CL    2,8(3)
         BNL   @@L131
@@L132   EQU   *
         L     12,0(,10)
         LA    15,22(0,0)
         B     @@L130
@@L131   EQU   *
         L     12,0(,10)
         MVC   88(4,13),=F'1'
         MVC   92(4,13),=F'8192'
         LA    1,88(,13)
         L     15,=V(CALLOC)
         BALR  14,15
         LR    8,15
         LA    15,12(0,0)
         LTR   8,8
         BE    @@L130
         ST    8,88(13)
         ST    3,92(13)
         LA    1,88(,13)
         L     15,=A(@@F6)
         BALR  14,15
         ST    8,88(13)
         ST    3,92(13)
         LA    1,88(,13)
         L     15,=A(@@F7)
         BALR  14,15
         LR    7,15
         LTR   15,15
         BNE   @@L137
         ST    8,88(13)
         MVC   92(4,13),4(11)
         LA    1,88(,13)
         L     15,=A(@@F8)
         BALR  14,15
         LR    7,15
@@L137   EQU   *
         L     12,0(,10)
         LTR   7,7
         BNE   @@L138
         LTR   6,6
         BE    @@L138
         LR    4,6
         LA    5,1380(0,0)
         LR    2,8
         LR    3,5
         MVCL  4,2
@@L138   EQU   *
         L     12,0(,10)
         ST    8,88(13)
         LA    1,88(,13)
         L     15,=V(FREE)
         BALR  14,15
         LR    15,7
@@L130   EQU   *
         L     12,0(,10)
* Function ffs_mkfs epilogue
         PDPEPIL
* Function ffs_mkfs literal pool
         DS    0F
         LTORG
* Function ffs_mkfs page table
         DS    0F
@@PGT7   EQU   *
         DC    A(@@PG7)
         END
