/* tests/unit/test_layer_ports.c — a port register is not a ship position
 * (core/layers.def, 2026-12-11).
 *
 * WD_PORTS (Wikidata ports and harbours) has registry category "maritime".
 * unified-ais-ships matches cat:maritime, and first match wins, so until it
 * was named in unified-port-infra's match it resolved to "Ships (AIS)" and
 * ~6.7k fixed ports were drawn as vessels. This pins the resolution and the
 * order that makes it hold: the ports row is above the AIS row. */
#include "core/layertab.h"
#include "source.h"

#include <stdio.h>
#include <string.h>

int main(void) {
  int fails = 0;
#define CHECK(c, m) do { if (c) printf("  ok    %s\n", m); else { printf("  FAIL  %s\n", m); fails++; } } while (0)
  registry_freeze();
  const char *l = layertab_layer_for_source("WD_PORTS");
  printf("  measured: WD_PORTS -> %s\n", l ? l : "(none)");
  CHECK(l && !strcmp(l, "unified-port-infra"), "WD_PORTS resolves to the ports layer");
  CHECK(!(l && !strcmp(l, "unified-ais-ships")), "and not to Ships (AIS)");
  int ports = -1, ais = -1;
  for (int i = 0; i < layertab_count(); i++) {
    const layer_row *r = layertab_at(i);
    if (!strcmp(r->id, "unified-port-infra")) ports = i;
    if (!strcmp(r->id, "unified-ais-ships")) ais = i;
  }
  CHECK(ports >= 0 && ais >= 0 && ports < ais, "the ports row sits above the AIS row (first match wins)");
  printf("%s\n", fails ? "FAILED" : "all passed");
  return fails ? 1 : 0;
}
