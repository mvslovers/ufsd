/* TSTUFSOB.C - the object of the SVC routine has nothing to relocate (#339)
**
** Host-only.  UFSD#SVC copies UFSDSVC into CSA as it is, so its object deck
** must hold no RLD record and enter at offset 0.  tools/check-svc-mirror.py
** reads the deck.  This test runs it where the deck exists: `mbt test` after
** `mbt build --all`, as the CI job `build` does.  Without build/ufsdsvc.o it
** fails.  Needs python3.
*/

#include <mbtcheck.h>
#include <stdlib.h>

int
main(void)
{
    CHECK_EQ(system("python3 tools/check-svc-mirror.py --object"), 0,
             "build/ufsdsvc.o has nothing to relocate and enters at 0");
    return mbt_test_summary("TSTUFSOB");
}
