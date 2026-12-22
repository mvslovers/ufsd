//UFSSWAP  JOB (ACCT),'SWAP UFSD',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//*
//* Spike ufsd#209 q2: copy the UFSD 1.6.0-dev modules (deployed to
//* UFSD.DEV.LINKLIB) into the library the started task runs from.  Run it
//* with UFSD stopped.  Throwaway container only.
//*
//COPY     EXEC PGM=IEBCOPY
//SYSPRINT DD  SYSOUT=*
//IN       DD  DSN=UFSD.DEV.LINKLIB,DISP=SHR
//OUT      DD  DSN=MVSLOVER.UFSD.LOADLIB,DISP=OLD
//SYSIN    DD  *
  COPY INDD=((IN,R)),OUTDD=OUT
  SELECT MEMBER=UFSD
  SELECT MEMBER=UFSDSSIR
  SELECT MEMBER=UFSDCLNP
  SELECT MEMBER=UFSFMT
/*
//
