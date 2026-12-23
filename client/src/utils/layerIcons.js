import { createElement } from 'react';
// Per-layer flat icon mapping, powered by react-icons (Material Design +
// Font Awesome where Material doesn't have a fit). Each entry is a React
// component; consumers render it inline (LayerPanel) or stringify it
// (MapView) to produce a raster for MapLibre's addImage.

import {
  MdPlace,
  MdPublic,
  MdWaves,
  MdAir,
  MdWarning,
  MdDangerous,
  MdLocalHospital,
  MdFavorite,
  MdLocalPolice,
  MdLocalFireDepartment,
  MdHome,
  MdBusinessCenter,
  MdLocationCity,
  MdAccountBalance,
  MdGavel,
  MdRestaurant,
  MdLocalBar,
  MdLocalCafe,
  MdLocalDrink,
  MdStore,
  MdLocalGroceryStore,
  MdElectricBolt,
  MdWater,
  MdWhatshot,
  MdCellTower,
  MdSatelliteAlt,
  MdCameraAlt,
  MdPeople,
  MdChat,
  MdTrain,
  MdDirectionsBus,
  MdDirectionsBoat,
  MdFlight,
  MdDirectionsCar,
  MdTraffic,
  MdAnchor,
  MdAttachMoney,
  MdTrendingUp,
  MdFactory,
  MdPrecisionManufacturing,
  MdMemory,
  MdShield,
  MdSecurity,
  MdRadar,
  MdPark,
  MdCastle,
  MdMuseum,
  MdStadium,
  MdAttractions,
  MdHotTub,
  MdDownhillSkiing,
  MdStar,
  MdTempleBuddhist,
  MdMic,
  MdBook,
  MdBathtub,
  MdEmojiFoodBeverage,
  MdAgriculture,
  MdDirectionsSubway,
  MdMap,
  MdEmergency,
  MdWindPower,
  MdOilBarrel,
  MdVolcano,
  MdFlood,
  MdNewspaper,
  MdDns,
  MdDirectionsBike,
  MdExplore,
  MdHealthAndSafety,
  MdFireExtinguisher,
  MdHeartBroken,
  MdChildCare,
  MdLocalLibrary,
  MdSportsSoccer,
  MdSupportAgent,
  MdSensors,
  MdDirectionsWalk,
  MdTour,
  MdWbSunny,
  MdGroups,
} from 'react-icons/md';

import { FaShip, FaBridge, FaFish, FaPlaneUp } from 'react-icons/fa6';

export const LAYER_ICONS = {
  // Environment
  earthquakes: MdEmergency,
  weather: MdAir,
  airQuality: MdAir,
  radiation: MdDangerous,
  river: MdWater,

  // Transport
  transport: MdTrain,
  unifiedHighway: MdDirectionsCar,
  flightAdsb: FaPlaneUp,

  // Transport (unified)
  unifiedTrains: MdTrain,
  unifiedSubways: MdDirectionsSubway,
  unifiedBuses: MdDirectionsBus,
  unifiedAisShips: FaShip,
  unifiedPortInfra: MdAnchor,

  // Infrastructure
  plateauBuildings: MdLocationCity,
  nuclearFacilities: MdDangerous,

  // Safety
  fireStationMap: MdLocalFireDepartment,
  crime: MdLocalPolice,

  // Cyber / OSINT
  cameras: MdCameraAlt,

  // Social
  population: MdPeople,
  twitterGeo: MdChat,
  facebookGeo: MdChat,

  // Economy / Statistics / Marketplace
  landPrice: MdAttachMoney,
  classifieds: MdStore,
  realEstate: MdHome,
  jobBoards: MdBusinessCenter,
  convenienceStores: MdLocalGroceryStore,
  tabelogRestaurants: MdRestaurant,

  // Government / Defense
  jsdfBases: MdShield,
  usfjBases: MdShield,
  radarSites: MdRadar,
  coastGuardStations: MdAnchor,

  // Industry
  autoPlants: MdPrecisionManufacturing,
  steelMills: MdFactory,
  petrochemical: MdFactory,
  refineries: MdOilBarrel,
  semiconductorFabs: MdMemory,
  shipyards: FaShip,
  petroleumStockpile: MdOilBarrel,
  windTurbines: MdWindPower,

  // Telecom
  satelliteGroundStations: MdSatelliteAlt,

  // Tourism / Culture
  nationalParks: MdPark,
  unescoHeritage: MdMuseum,
  castles: MdCastle,
  museums: MdMuseum,
  stadiums: MdStadium,
  racetracks: MdAttractions,
  shrineTemple: MdTempleBuddhist,
  onsenMap: MdHotTub,
  skiResorts: MdDownhillSkiing,
  animePilgrimage: MdStar,

  // Food / Agriculture
  sakeBreweries: MdLocalBar,
  wineriesCraftbeer: MdLocalBar,
  fishMarkets: FaFish,
  wagyuRanches: MdAgriculture,
  teaZones: MdEmojiFoodBeverage,
  ricePaddies: MdAgriculture,

  // Pop Culture
  vendingMachines: MdLocalDrink,
  karaokeChains: MdMic,
  mangaNetCafes: MdBook,
  sentoPublicBaths: MdBathtub,
  themedCafes: MdLocalCafe,

  // External Mapping
  googleMyMaps: MdMap,

  // Wave 15 — SOCINT / news
  yahooRealtime: MdTrendingUp,
  mastodonJpInstances: MdChat,
  blueskyJetstreamJp: MdChat,
  wikipediaJaRecent: MdBook,
  osmChangesetsJp: MdMap,

  // ── Server layers (GET /api/layers, native/core/layers.def) with no
  // client presentation entry. Keyed by the SERVER id verbatim: buildCatalog
  // uses that id as the catalogue id of a server-only layer, so a new curated
  // layer needs exactly one line here (without it, it falls back to MdPlace).
  // Picked by the layer's data_type, noted on each line.
  'police-crime-heatmap': MdLocalPolice,      // crime-density
  'police-crime-points': MdGavel,             // crime-report
  'police-facilities': MdLocalPolice,         // facility-location
  'public-safety': MdHealthAndSafety,         // facilities, zones, incidents
  'safety-equipment': MdFireExtinguisher,     // safety-equipment-location
  emergency: MdEmergency,                     // emergency-event
  hazard: MdWarning,                          // hazard-zone
  volcanoes: MdVolcano,                       // volcanic-activity
  wildfires: MdWhatshot,                      // wildfire-incident
  floods: MdFlood,                            // flood-observation
  ocean: MdWaves,                             // ocean-observation
  environment: MdPark,                        // environmental-observation
  'maritime-chokepoints': MdAnchor,           // chokepoint
  shipping: MdDirectionsBoat,                 // maritime-traffic
  'airspace-zones': MdRadar,                  // airspace-boundary
  'unified-airports': MdFlight,               // airport-facility
  'transit-vehicles': MdDirectionsBus,        // transit-vehicle-position
  'bike-share-stations': MdDirectionsBike,    // bike-share-station
  'traffic-incidents': MdTraffic,             // traffic-incident
  'satellite-orbits': MdSatelliteAlt,         // satellite-orbit
  'geomagnetic-observatories': MdExplore,     // geomagnetic-observatory
  'fireball-events': MdStar,                  // fireball-detection
  'world-places': MdPublic,                   // gazetteer-place
  geodata: MdMap,                             // geospatial-reference
  'malware-c2': MdDangerous,                  // c2-server
  cyber: MdSecurity,                          // threat-indicator
  'dns-web': MdDns,                           // dns-web-record
  telecom: MdCellTower,                       // telecom-infrastructure
  'news-geotagged': MdNewspaper,              // news-article
  'telegram-geotagged': MdChat,               // social-post
  energy: MdElectricBolt,                     // energy-infrastructure
  infrastructure: FaBridge,                   // infrastructure-asset
  'offshore-platforms': MdOilBarrel,          // offshore-platform
  health: MdLocalHospital,                    // health-statistic
  'health-estimates': MdFavorite,             // health-prevalence-estimate
  economy: MdTrendingUp,                      // economic-statistic
  'business-registrations': MdBusinessCenter, // business-registration
  defense: MdShield,                          // defense-data
  'government-data': MdAccountBalance,        // open-dataset
  'health-facilities':            MdLocalHospital,  // health-facility
  'mortality-cases':              MdHeartBroken,    // mortality-case
  'childcare-facilities':         MdChildCare,      // childcare-facility
  'public-facilities':            MdLocalLibrary,   // public-facility
  'sports-recreation-facilities': MdSportsSoccer,   // sports-facility
  'service-requests':             MdSupportAgent,   // service-request
  'traffic-counts':               MdSensors,        // traffic-count
  'footfall-counts':              MdDirectionsWalk, // people-count
  'cultural-heritage':            MdMuseum,         // cultural-heritage-site
  'points-of-interest':           MdTour,           // point-of-interest
  'resource-extraction':          MdOilBarrel,      // extraction-site
  'space-weather':                MdWbSunny,        // space-weather-data
  'association-registrations':    MdGroups,         // association-registration
};

export function getLayerIcon(layerId) {
  return LAYER_ICONS[layerId] || MdPlace;
}

// Module-level component so callers render a layer's icon without creating a
// component type during their own render.
export function LayerIcon({ layerId, ...props }) {
  return createElement(getLayerIcon(layerId), props);
}
