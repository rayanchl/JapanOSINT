import { describe, it, expect } from 'vitest';
import { LAYER_DEFINITIONS } from '../layerDefinitions.js';
import { buildCatalog } from '../layerCatalog.js';

// WEB-11 guard. Every key of the client presentation table whose endpoint slug
// matches no server layer is `clientOnly`: it is fetched from the legacy
// GET /api/data/<slug>, a route that can RUN A COLLECTOR on a miss and whose
// liveness nothing can check from here. The fallback stays (it is how a layer
// the server does not declare still shows), but the set of such definitions
// is frozen: adding a definition must be a deliberate edit of this list, with
// the reviewer asking whether the layer should be a server layer instead.
// Remove a name here when its definition is deleted; never add one to make a
// red test green without that question.
const ALLOWED_CLIENT_LAYER_DEFINITIONS = [
  "aidHumanitarian",
  "airQuality",
  "animePilgrimage",
  "autoPlants",
  "aviationData",
  "blueskyJetstreamJp",
  "cameras",
  "castles",
  "classifieds",
  "coastGuardStations",
  "commerceTrade",
  "conflictEvents",
  "conflictFrontlines",
  "conflictZones",
  "constructionLand",
  "convenienceStores",
  "countryRisk",
  "demographicsSociety",
  "disasterAlerts",
  "disasterResponse",
  "earthquakes",
  "estatData",
  "facebookGeo",
  "financeMarkets",
  "fireStationMap",
  "fishMarkets",
  "flightAdsb",
  "gdeltEvents",
  "geothermalProjects",
  "geothermalSprings",
  "googleMyMaps",
  "googleTrendsJp",
  "internetInfra",
  "investigationTools",
  "jmaHazardData",
  "jmaOceanData",
  "jmaSeismicData",
  "jmaWeatherData",
  "jobBoards",
  "jpArchives",
  "jpBbsForums",
  "jpBojData",
  "jpBusinessData",
  "jpCamDiscovery",
  "jpCiniiResearch",
  "jpCorporateFilings",
  "jpCyberRecon",
  "jpEstatDashboard",
  "jpFinancePivots",
  "jpGeoReference",
  "jpGovtData",
  "jpGovtPivots",
  "jpHealthData",
  "jpJpcert",
  "jpJpxMarkets",
  "jpLocalNews",
  "jpManholeSakura",
  "jpMediaFeeds",
  "jpMlitGeo",
  "jpMunicipalData",
  "jpNdlData",
  "jpOpenalex",
  "jpPeeringdb",
  "jpPoliceData",
  "jpPowerGrid",
  "jpPowerUtilities",
  "jpSafecast",
  "jpSatelliteImagery",
  "jpSearchCultural",
  "jpSocialMedia",
  "jpTransportData",
  "jpWekoRepos",
  "jsdfBases",
  "karaokeChains",
  "labourEmployment",
  "lawEnforcement",
  "legalCourts",
  "liveTv",
  "malwareLinks",
  "mangaNetCafes",
  "maritimeData",
  "mastodonJpInstances",
  "mediaNews",
  "mlitData",
  "museums",
  "nationalParks",
  "naturalEvents",
  "nuclearFacilities",
  "onsenMap",
  "osmChangesetsJp",
  "petrochemical",
  "petroleumStockpile",
  "plateauBuildings",
  "politicsParliament",
  "population",
  "publicRegistries",
  "racetracks",
  "radarSites",
  "radiation",
  "realEstate",
  "refineries",
  "regulatoryEnforcement",
  "resasData",
  "research",
  "ricePaddies",
  "river",
  "sakeBreweries",
  "satelliteGroundStations",
  "satelliteImagery",
  "semiconductorFabs",
  "sentoPublicBaths",
  "shipyards",
  "shrineTemple",
  "skiResorts",
  "spaceEvents",
  "stadiums",
  "steelMills",
  "supplyChainFacilities",
  "suumoRentalDensity",
  "tabelogRestaurants",
  "teaZones",
  "technologyData",
  "themedCafes",
  "threatIntel",
  "transport",
  "twitterGeo",
  "unescoHeritage",
  "unifiedAisShips",
  "unifiedBuses",
  "unifiedHighway",
  "unifiedPortInfra",
  "unifiedStationFootprints",
  "unifiedStations",
  "unifiedSubways",
  "unifiedTrains",
  "usfjBases",
  "vendingMachines",
  "wagyuRanches",
  "weather",
  "weatherAlerts",
  "webcamsGlobal",
  "wikimediaCommonsJp",
  "wikipediaJaRecent",
  "windTurbines",
  "wineriesCraftbeer",
  // Client-rendered weather toggles (endpoint: null, like plateauBuildings):
  // never fetched from /api/data, the map feature reads public tiles / the
  // engine wind route itself (world/features/{rainRadar,windLayer,liveClouds}).
  "worldClouds",
  "worldRainRadar",
  "worldWind",
  "yahooRealtime"
];

describe('client layer definitions (clientOnly fallback allow-list)', () => {
  it('has no definition outside the allow-list', () => {
    const unlisted = Object.keys(LAYER_DEFINITIONS).filter((k) => !ALLOWED_CLIENT_LAYER_DEFINITIONS.includes(k));
    expect(unlisted).toEqual([]);
  });
  it('allow-list has no stale names (deleted definitions leave the list)', () => {
    const stale = ALLOWED_CLIENT_LAYER_DEFINITIONS.filter((k) => !(k in LAYER_DEFINITIONS));
    expect(stale).toEqual([]);
  });
  it('without a server catalogue every definition is clientOnly — the fallback itself still works', () => {
    const cat = buildCatalog([], LAYER_DEFINITIONS);
    const only = Object.keys(cat).filter((k) => cat[k].clientOnly && LAYER_DEFINITIONS[k]);
    expect(only.sort()).toEqual([...ALLOWED_CLIENT_LAYER_DEFINITIONS].sort());
  });
  it('a definition the server also declares is NOT clientOnly (so only genuinely local ones need listing)', () => {
    const first = Object.entries(LAYER_DEFINITIONS)[0];
    const slug = String(first[1].endpoint).split('/').filter(Boolean).pop();
    const cat = buildCatalog([{ id: slug, name: 'x', category: 'x' }], { [first[0]]: first[1] });
    expect(cat[first[0]].clientOnly).toBe(false);
  });
});

import { loadProgress } from '../layerCatalog.js';

describe('loadProgress (WEB-10)', () => {
  it('states N of M while pages are still arriving, and nothing once done', () => {
    const fc = { features: [{}, {}], _meta: { client_loading: true, records_used: 5000, records_available: 123456, pages: 1 } };
    expect(loadProgress(fc)).toBe('Loading 5,000 of 123,456 records (page 1)');
    expect(loadProgress({ features: [], _meta: { client_loading: true, records_available: null, records_used: 0 } })).toMatch(/unreported total/);
    expect(loadProgress({ features: [], _meta: { records_used: 5 } })).toBeNull();
  });
});
