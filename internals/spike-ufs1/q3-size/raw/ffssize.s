         COPY  PDPTOP
         CSECT
* X-var szfs
         ENTRY SZFS
         DS    0F
SZFS     EQU   *
         DS    XL1380
* X-var szcg
         ENTRY SZCG
         DS    0F
SZCG     EQU   *
         DS    XL172
* X-var szdino
         ENTRY SZDINO
         DS    0F
SZDINO   EQU   *
         DS    XL128
* X-var szcsum
         ENTRY SZCSUM
         DS    0F
SZCSUM   EQU   *
         DS    XL16
* X-var szffs
         ENTRY SZFFS
         DS    0F
SZFFS    EQU   *
         DS    XL1416
* X-var szslot
         ENTRY SZSLOT
         DS    0F
SZSLOT   EQU   *
         DS    XL12
* X-var szio
         ENTRY SZIO
         DS    0F
SZIO     EQU   *
         DS    XL12
* X-var szmkp
         ENTRY SZMKP
         DS    0F
SZMKP    EQU   *
         DS    XL36
         END
