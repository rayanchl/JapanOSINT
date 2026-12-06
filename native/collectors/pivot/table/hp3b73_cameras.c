/* Batch 73 - traffic cameras found while re-measuring the camera fleet
 * (2026-12-06, every scheduled camera source run through the engine: 524
 * rows, 480 storing). Operator-published listings only.
 *
 * North Carolina DOT's DriveNC runs the same 511 platform as Ontario, Alberta,
 * Georgia and a dozen others already registered (`/map/mapIcons/Cameras`):
 * the map's own unauthenticated camera layer. Its documented API
 * (/api/v2/get/cameras) needs a developer key since 2026, as Ontario's and
 * Alberta's now do (collectors/sources/trn_common.inc).
 */
#include "lib/hpengine.h"

static const hp_source HP3B73_CAMERAS[] = {
  { .id = "JO73_CAM_US_NC_DRIVENC_MAPICONS", .name = "DriveNC (North Carolina DOT) - complete traffic camera inventory (map icons)",
    .name_ja = "ノースカロライナ州 DriveNC 交通カメラ全件（地図アイコン）",
    .category = "infrastructure", .portal = "https://www.drivenc.gov",
    .record_type = "camera-location",
    .tags = "\"webcam\",\"camera\",\"511\",\"traffic\",\"north-carolina\",\"usa\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://www.drivenc.gov/map/mapIcons/Cameras",
    .array_path = "item2",
    .id_keys = "itemId",
    .interval = 86400,
    .lat_key = "location.0",
    .lon_key = "location.1",
    .timeout_ms = 40000,
    .title_keys = "itemId",
    .description = "Unauthenticated map-icon feed of North Carolina DOT's DriveNC camera "
      "layer: each camera site's id and [lat, lon] (71,943 bytes on "
      "2026-12-06). The still image of a site is served by the same host "
      "under /map/Cctv/<itemId>. The documented camera API on the same host "
      "needs a developer key." },
};
HP_REGISTER_TABLE(HP3B73_CAMERAS)
