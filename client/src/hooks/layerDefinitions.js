// The client PRESENTATION table for map layers: colour, icon, category
// fallback, and flags (hidden = fused into a unified layer; sensitive = PII
// opt-in; temporal = has a year_month window selector).
//
// This is NOT the registry of layers. GET /api/layers is (see
// useLayerCatalog.js / layerCatalog.js): the server declares each layer's
// id, category, data_type, modality and member sources, and entries here are
// merged onto that as decoration. A client entry whose endpoint slug matches
// a server layer id keeps its camelCase key so the per-layer paint overrides
// in MapView, the icon table and the popup renderers keep addressing it; a
// client entry with no server counterpart is fetched from /api/data/<slug>
// as before (`clientOnly`).
//
// Ten entries used to point at /api/data paths that 404 permanently
// (crime, weather, earthquake, population, transport, landprice, river,
// radiation, air-quality, gdelt). Eight of those ARE server layers and are
// now served from /api/layers/<id>/geojson through the catalogue; `landPrice`
// has no server layer and was deleted; `crime` was deleted in favour of the
// server's police-crime-points / police-crime-heatmap / police-facilities.
//
// Five more were deleted on 2026-11-07 for the same reason: nowphasWave
// (/api/data/nowphas-wave), droneNofly (drone-nofly), jcgPatrol (jcg-patrol),
// ccsProjects (ccs-projects) and niconicoRanking (niconico-ranking). None of
// those slugs is a /api/layers id or a registered source id (searched across
// native/ for each quoted slug), so every toggle was a 404 shown as an empty
// layer. `nowphas-wave` is still named as a member in core/layers.def's
// jma-ocean-data match list, but no source registers under it either; NOWPHAS
// buoys reach the map through that server layer when a source exists.
//
// 96 more were deleted on 2026-12-23 (owner's decision: the web map shows
// what iOS shows). Each fetched /api/data/<source-id> for ONE source that is
// also a member of a curated server layer (aed-map in `health`, shodan-iot in
// `cyber`, ...), so turning both on drew the same points twice. Their data
// reaches the map through that server layer.

const LAYER_DEFINITIONS = {
  earthquakes: {
    name: 'Earthquakes',
    icon: '\u{1F534}',
    color: '#ff4444',
    endpoint: '/api/data/earthquakes',
    category: 'Environment',
  },
  weather: {
    name: 'Weather',
    icon: '\u{1F324}',
    color: '#4fc3f7',
    endpoint: '/api/data/weather',
    category: 'Environment',
  },
  // The server's `transport` layer is "Transport (Other)": layer/cat transport
  // sources no unified-* row claims (core/layers.def: first match wins, one
  // layer per source), so it duplicates nothing. The hidden flag dated from
  // 2026-04 (b5d217ee), when /api/data/transport was the Japan station list the
  // unified layers replaced; kept, it would hide those sources entirely.
  transport: {
    name: 'Transit Stations',
    icon: '\u{1F683}',
    color: '#66bb6a',
    endpoint: '/api/data/transport',
    category: 'Transport',
  },
  airQuality: {
    name: 'Air Quality',
    icon: '\u{1F4A8}',
    color: '#ffb74d',
    endpoint: '/api/data/air-quality',
    category: 'Environment',
  },
  radiation: {
    name: 'Radiation',
    icon: '\u{2622}',
    color: '#ffd600',
    endpoint: '/api/data/radiation',
    category: 'Safety',
  },
  cameras: {
    name: 'Cameras',
    icon: '\u{1F4F7}',
    color: '#ce93d8',
    endpoint: '/api/data/cameras',
    category: 'Cyber',
  },
  population: {
    name: 'Population',
    icon: '\u{1F465}',
    color: '#4dd0e1',
    endpoint: '/api/data/population',
    category: 'Social',
  },
  river: {
    name: 'River Levels',
    icon: '\u{1F30A}',
    color: '#42a5f5',
    endpoint: '/api/data/river',
    category: 'Environment',
  },
  // ── Social Media Geo (expanded) ─────────────────────────────────
  twitterGeo: {
    name: 'Twitter/X Geo',
    icon: '\u{1F426}',
    color: '#1da1f2',
    endpoint: '/api/data/twitter-geo',
    category: 'Social',
  },
  facebookGeo: {
    name: 'Facebook Check-ins',
    icon: '\u{1F4D8}',
    color: '#4267b2',
    endpoint: '/api/data/facebook-geo',
    category: 'Social',
  },
  // ── Marketplace / Classifieds ───────────────────────────────────
  classifieds: {
    name: 'Classifieds (Jmty)',
    icon: '\u{1F4DD}',
    color: '#ff9800',
    endpoint: '/api/data/classifieds',
    category: 'Marketplace',
  },
  realEstate: {
    name: 'Real Estate (Suumo)',
    icon: '\u{1F3D8}',
    color: '#8bc34a',
    endpoint: '/api/data/real-estate',
    category: 'Marketplace',
  },
  jobBoards: {
    name: 'Job Boards',
    icon: '\u{1F4BC}',
    color: '#a1887f',
    endpoint: '/api/data/job-boards',
    category: 'Marketplace',
  },

  // ── Transport (nationwide) ──────────────────────────────────────
  unifiedHighway: {
    name: 'Expressways',
    icon: '\u{1F6E3}',
    color: '#9e9e9e',
    endpoint: '/api/data/unified-highway',
    category: 'Transport',
  },
  // The server's unified-flights layer (core/layers.def): Japan's flight-adsb,
  // the worldwide world-aircraft feed (OpenSky / adsb.fi) and the adsb.fi /
  // adsb.lol military feeds, drawn with the aircraft renderer. Before
  // 2026-12-09 this read the Japan-only /api/data/flight-adsb.
  flightAdsb: {
    name: 'Planes',
    icon: '\u{2708}',
    color: '#7c4dff',
    endpoint: '/api/data/unified-flights',
    category: 'Transport',
  },

  // ── Infrastructure ──────────────────────────────────────────────
  plateauBuildings: {
    name: 'PLATEAU 3D Buildings',
    icon: '\u{1F3D9}',
    color: '#90a4ae',
    endpoint: null,
    clientRendered: true,
    category: 'Infrastructure',
  },

  // ── Weather overlays (client-rendered, world/features) ──────────
  // Toggles only: the map feature owns its sources and its dock box. Rain and
  // clouds read the providers' public, CORS-open frame lists and tiles in the
  // browser (world/weather/frames.js); wind reads the engine's GFS grid at
  // /api/world/weather/wind and says "unavailable" when that route is absent.
  worldRainRadar: {
    name: 'Rain Radar (RainViewer / JMA Nowcast)',
    icon: '\u{1F327}',
    color: '#00a3e0',
    endpoint: null,
    clientRendered: true,
    category: 'Weather',
  },
  worldWind: {
    name: 'Wind (NOAA GFS)',
    icon: '\u{1F4A8}',
    color: '#7fd3e6',
    endpoint: null,
    clientRendered: true,
    category: 'Weather',
  },
  worldClouds: {
    name: 'Live Clouds (GMGSI / Himawari)',
    icon: '\u{2601}',
    color: '#cfd8dc',
    endpoint: null,
    clientRendered: true,
    category: 'Weather',
  },
  nuclearFacilities: {
    name: 'Nuclear Facilities',
    icon: '\u{2622}',
    color: '#76ff03',
    endpoint: '/api/data/nuclear-facilities',
    category: 'Infrastructure',
  },

  // ── Wave 1: Public Safety + Disaster ────────────────────────────
  fireStationMap: {
    name: 'Fire Stations',
    icon: '\u{1F692}',
    color: '#d84315',
    endpoint: '/api/data/fire-station-map',
    category: 'Safety',
  },

  // ── Wave 2: Health + Statistics + Commerce ──────────────────────
  convenienceStores: {
    name: 'Konbini',
    icon: '\u{1F3EA}',
    color: '#43a047',
    endpoint: '/api/data/convenience-stores',
    category: 'Marketplace',
  },
  tabelogRestaurants: {
    name: 'Restaurants',
    icon: '\u{1F371}',
    color: '#fb8c00',
    endpoint: '/api/data/tabelog-restaurants',
    category: 'Marketplace',
  },

  // Wave 4: Government + Defense
  jsdfBases: {
    name: 'JSDF Bases',
    icon: '\u{1F396}',
    color: '#33691e',
    endpoint: '/api/data/jsdf-bases',
    category: 'Defense',
  },
  usfjBases: {
    name: 'USFJ Bases',
    icon: '\u{1F1FA}',
    color: '#1a237e',
    endpoint: '/api/data/usfj-bases',
    category: 'Defense',
  },
  radarSites: {
    name: 'Radar Sites',
    icon: '\u{1F4E1}',
    color: '#bf360c',
    endpoint: '/api/data/radar-sites',
    category: 'Defense',
  },
  coastGuardStations: {
    name: 'Coast Guard Stations',
    icon: '\u{1F6F0}',
    color: '#0277bd',
    endpoint: '/api/data/coast-guard-stations',
    category: 'Defense',
  },

  // Wave 5: Industry + Energy Deep
  autoPlants: {
    name: 'Auto Plants',
    icon: '\u{1F697}',
    color: '#d84315',
    endpoint: '/api/data/auto-plants',
    category: 'Industry',
  },
  steelMills: {
    name: 'Steel Mills',
    icon: '\u{1F3ED}',
    color: '#5d4037',
    endpoint: '/api/data/steel-mills',
    category: 'Industry',
  },
  petrochemical: {
    name: 'Petrochemical',
    icon: '\u{2697}',
    color: '#6a1b9a',
    endpoint: '/api/data/petrochemical',
    category: 'Industry',
  },
  refineries: {
    name: 'Oil Refineries',
    icon: '\u{26FD}',
    color: '#e65100',
    endpoint: '/api/data/refineries',
    category: 'Industry',
  },
  semiconductorFabs: {
    name: 'Semiconductor Fabs',
    icon: '\u{1F4BB}',
    color: '#1565c0',
    endpoint: '/api/data/semiconductor-fabs',
    category: 'Industry',
  },
  shipyards: {
    name: 'Shipyards',
    icon: '\u{1F6A2}',
    color: '#00695c',
    endpoint: '/api/data/shipyards',
    category: 'Industry',
  },
  petroleumStockpile: {
    name: 'Petroleum Stockpile',
    icon: '\u{1F6E2}',
    color: '#bf360c',
    endpoint: '/api/data/petroleum-stockpile',
    category: 'Industry',
  },
  geothermalSprings: {
    name: 'Geothermal Springs',
    icon: '\u{2668}',
    color: '#7e57c2',
    endpoint: '/api/data/geothermal-springs',
    category: 'Industry',
  },
  geothermalProjects: {
    name: 'Geothermal Projects',
    icon: '\u{1F30B}',
    color: '#5e35b1',
    endpoint: '/api/data/geothermal-projects',
    category: 'Industry',
  },
  windTurbines: {
    name: 'Wind Turbines',
    icon: '\u{1F300}',
    color: '#43a047',
    endpoint: '/api/data/wind-turbines',
    category: 'Industry',
  },

  // Wave 6: Telecom + Internet Infrastructure
  satelliteGroundStations: {
    name: 'Satellite Ground Stations',
    icon: '\u{1F6F0}',
    color: '#ffa726',
    endpoint: '/api/data/satellite-ground-stations',
    category: 'Satellite',
  },
  satelliteImagery: {
    name: 'Satellite Imagery',
    icon: '\u{1F30D}',
    color: '#64b5f6',
    endpoint: '/api/data/satellite-imagery',
    category: 'Satellite',
  },

  // ── Wave 7: Tourism + Culture ───────────────────────────────────
  nationalParks: {
    name: 'National Parks',
    icon: '\u{1F3DE}',
    color: '#2e7d32',
    endpoint: '/api/data/national-parks',
    category: 'Tourism',
  },
  unescoHeritage: {
    name: 'UNESCO Heritage',
    icon: '\u{1F3DB}',
    color: '#ffa000',
    endpoint: '/api/data/unesco-heritage',
    category: 'Tourism',
  },
  castles: {
    name: 'Castles',
    icon: '\u{1F3F0}',
    color: '#8d6e63',
    endpoint: '/api/data/castles',
    category: 'Tourism',
  },
  museums: {
    name: 'Museums',
    icon: '\u{1F3DB}',
    color: '#5e35b1',
    endpoint: '/api/data/museums',
    category: 'Tourism',
  },
  stadiums: {
    name: 'Stadiums',
    icon: '\u{1F3DF}',
    color: '#00897b',
    endpoint: '/api/data/stadiums',
    category: 'Tourism',
  },
  racetracks: {
    name: 'Racetracks',
    icon: '\u{1F3C7}',
    color: '#c2185b',
    endpoint: '/api/data/racetracks',
    category: 'Tourism',
  },
  shrineTemple: {
    name: 'Shrines & Temples',
    icon: '\u{26E9}',
    color: '#b71c1c',
    endpoint: '/api/data/shrine-temple',
    category: 'Culture',
  },
  onsenMap: {
    name: 'Onsen (Hot Springs)',
    icon: '\u{2668}',
    color: '#ef6c00',
    endpoint: '/api/data/onsen-map',
    category: 'Culture',
  },
  skiResorts: {
    name: 'Ski Resorts',
    icon: '\u{1F3BF}',
    color: '#0288d1',
    endpoint: '/api/data/ski-resorts',
    category: 'Tourism',
  },
  animePilgrimage: {
    name: 'Anime Pilgrimage',
    icon: '\u{1F38C}',
    color: '#e91e63',
    endpoint: '/api/data/anime-pilgrimage',
    category: 'Culture',
  },

  // ── Wave 9: Food + Agriculture ──────────────────────────────────
  sakeBreweries: {
    name: 'Sake Breweries',
    icon: '\u{1F376}',
    color: '#7986cb',
    endpoint: '/api/data/sake-breweries',
    category: 'Food',
  },
  wineriesCraftbeer: {
    name: 'Wineries & Craft Beer',
    icon: '\u{1F377}',
    color: '#ad1457',
    endpoint: '/api/data/wineries-craftbeer',
    category: 'Food',
  },
  fishMarkets: {
    name: 'Fish Markets',
    icon: '\u{1F41F}',
    color: '#0288d1',
    endpoint: '/api/data/fish-markets',
    category: 'Food',
  },
  wagyuRanches: {
    name: 'Wagyu Ranches',
    icon: '\u{1F404}',
    color: '#6d4c41',
    endpoint: '/api/data/wagyu-ranches',
    category: 'Food',
  },
  teaZones: {
    name: 'Tea Zones',
    icon: '\u{1F375}',
    color: '#43a047',
    endpoint: '/api/data/tea-zones',
    category: 'Agriculture',
  },
  ricePaddies: {
    name: 'Rice Paddies',
    icon: '\u{1F33E}',
    color: '#9ccc65',
    endpoint: '/api/data/rice-paddies',
    category: 'Agriculture',
  },

  // ── Wave 10: Niche + Pop Culture ────────────────────────────────
  vendingMachines: {
    name: 'Vending Machines',
    icon: '\u{1F964}',
    color: '#e91e63',
    endpoint: '/api/data/vending-machines',
    category: 'Culture',
  },
  karaokeChains: {
    name: 'Karaoke Chains',
    icon: '\u{1F3A4}',
    color: '#d81b60',
    endpoint: '/api/data/karaoke-chains',
    category: 'Culture',
  },
  mangaNetCafes: {
    name: 'Manga / Net Cafes',
    icon: '\u{1F4D6}',
    color: '#8e24aa',
    endpoint: '/api/data/manga-net-cafes',
    category: 'Culture',
  },
  sentoPublicBaths: {
    name: 'Sento Public Baths',
    icon: '\u{1F6C0}',
    color: '#0097a7',
    endpoint: '/api/data/sento-public-baths',
    category: 'Culture',
  },
  themedCafes: {
    name: 'Themed Cafes',
    icon: '\u{1F431}',
    color: '#f06292',
    endpoint: '/api/data/themed-cafes',
    category: 'Culture',
  },

  // ── Wave 11: External Mapping Platforms ─────────────────────────
  googleMyMaps: {
    name: 'Google My Maps',
    icon: '\u{1F5FA}',
    color: '#ea4335',
    endpoint: '/api/data/google-my-maps',
    category: 'Mapping',
  },
  // -- Unified transport collectors (fused + deduped) --
  // The moving vehicles on these three layers are a MIX: schedule-backed GTFS
  // positions where /api/transit/active-trips has a trip, and browser-computed
  // estimates everywhere else (useLiveVehicles.js). The label says so, because
  // a toggle reading plain "Trains & Subways" invites the reader to treat every
  // marker as an observation. On the map the two are drawn differently — solid
  // icon = observed, hollow ring = estimated.
  unifiedTrains: {
    name: 'Trains & Subways',
    subtitle: 'live where scheduled, else estimated',
    icon: '\u{1F686}',
    color: '#2e7d32',
    endpoint: '/api/data/unified-trains',
    category: 'Transport',
  },
  // Subways are folded into the Trains toggle — visibility auto-mirrors
  // unifiedTrains so subway features still render via the unified-stations
  // line-dot layer. Hidden from LayerPanel.
  unifiedSubways: {
    name: 'Subways & Trams',
    icon: '\u{1F687}',
    color: '#ff7043',
    endpoint: '/api/data/unified-subways',
    category: 'Transport',
    hidden: true,
  },
  unifiedBuses: {
    name: 'Buses',
    subtitle: 'live where scheduled, else estimated',
    icon: '\u{1F68C}',
    color: '#fb8c00',
    endpoint: '/api/data/unified-buses',
    category: 'Transport',
  },
  unifiedAisShips: {
    name: 'Ships',
    icon: '\u{1F6A2}',
    color: '#0277bd',
    endpoint: '/api/data/unified-ais-ships',
    category: 'Transport',
  },
  unifiedPortInfra: {
    name: 'Ports',
    icon: '\u{2693}',
    color: '#1565c0',
    endpoint: '/api/data/unified-port-infra',
    category: 'Transport',
  },
  // Pin stack + station footprints auto-follow Trains / Subways / Buses
  // visibility. Hidden from LayerPanel. Loaded when any mode is on; each
  // feature carries `mode_set` so the client filters the on-map pins and
  // fills to only the currently-enabled modes.
  unifiedStations: {
    name: 'Stations (auto)',
    icon: '\u{1F68F}',
    color: '#eceff1',
    endpoint: '/api/data/unified-stations',
    category: 'Transport',
    hidden: true,
  },
  unifiedStationFootprints: {
    name: 'Station Footprints (auto)',
    icon: '\u{1F3E2}',
    color: '#90a4ae',
    endpoint: '/api/data/unified-station-footprints',
    category: 'Transport',
    hidden: true,
  },
  // Wave 11 (cont.) — only the geospatial ones get map layers
  suumoRentalDensity: {
    name: 'Rental Density',
    icon: '\u{1F3E0}',
    color: '#ab47bc',
    endpoint: '/api/data/suumo-rental-density',
    category: 'Social',
  },

  // ── Intelligence ────────────────────────────────────────────────
  gdeltEvents: {
    name: 'GDELT Events',
    icon: '\u{1F30D}',
    color: '#ff8a65',
    endpoint: '/api/data/gdelt',
    category: 'Intelligence',
  },

  // ── World hazards / conflict (server layers, core/layers.def) ───
  // Presentation only: the server declares membership and modality. The
  // paint overrides in MapView colour by the upstream's own fields (GDACS
  // alert level, GDELT QuadClass, DeepState fill) and never invent a value.
  disasterAlerts: {
    name: 'Disaster Alerts (GDACS)',
    icon: '\u{26A0}',
    color: '#ff7043',
    endpoint: '/api/data/disaster-alerts',
    category: 'Safety',
  },
  naturalEvents: {
    name: 'Natural Events (EONET)',
    icon: '\u{1F32A}',
    color: '#ffb300',
    endpoint: '/api/data/natural-events',
    category: 'Environment',
  },
  weatherAlerts: {
    name: 'Weather Alerts',
    icon: '\u{26C8}',
    color: '#ab47bc',
    endpoint: '/api/data/weather-alerts',
    category: 'Environment',
  },
  conflictFrontlines: {
    name: 'Conflict Frontlines',
    icon: '\u{2694}',
    color: '#e53935',
    endpoint: '/api/data/conflict-frontlines',
    category: 'Intelligence',
  },
  // Derived/measured world products (core/conflict_zones.h,
  // core/country_risk.h): zones are grid cells of stored conflict events,
  // coloured by their own event count; country risk colours each outline by
  // INFORM Risk as published (no value → grey, never a guess).
  conflictZones: {
    name: 'Conflict Zones (event density)',
    icon: '\u{1F525}',
    color: '#c62828',
    endpoint: '/api/data/conflict-zones',
    category: 'Intelligence',
  },
  conflictEvents: {
    name: 'Conflict Events (UCDP, ACLED)',
    icon: '\u{1F4A5}',
    color: '#ad1457',
    endpoint: '/api/data/conflict-events',
    category: 'Intelligence',
  },
  countryRisk: {
    name: 'Country Risk Indicators',
    icon: '\u{1F6E1}',
    color: '#8e24aa',
    endpoint: '/api/data/country-risk',
    category: 'Safety',
  },

  // ── Supply chain, observed malware links, live TV (core/layers.def) ──
  // Presentation only. supply-chain-facilities: registry sites (Wikidata,
  // Open Supply Hub), never a scored list. malware-links: payload host -> C2
  // links two abuse.ch records state, drawn as great-circle arcs (data_type
  // malware-observed-link, renderers/modalityRenderers.js). live-tv: iptv-org
  // channels at their broadcaster's HQ; playable on the camera wall.
  supplyChainFacilities: {
    name: 'Supply-Chain Facilities',
    icon: '\u{1F3ED}',
    color: '#8d6e63',
    endpoint: '/api/data/supply-chain-facilities',
    category: 'Infrastructure',
  },
  malwareLinks: {
    name: 'Malware Links (observed)',
    icon: '\u{1F517}',
    color: '#ff1744',
    endpoint: '/api/data/malware-links',
    category: 'Cyber',
  },
  liveTv: {
    name: 'Live TV (broadcaster HQ)',
    icon: '\u{1F4FA}',
    color: '#7e57c2',
    endpoint: '/api/data/live-tv',
    category: 'Social',
  },

  // ── Wave 15: SOCINT / news ───────────────────────────────────────
  yahooRealtime: {
    name: 'Yahoo! Realtime',
    icon: '\u{1F525}',
    color: '#e64a19',
    endpoint: '/api/data/yahoo-realtime',
    category: 'Social',
  },
  mastodonJpInstances: {
    name: 'Mastodon JP',
    icon: '\u{1F418}',
    color: '#3f51b5',
    endpoint: '/api/data/mastodon-jp-instances',
    category: 'Social',
  },
  blueskyJetstreamJp: {
    name: 'Bluesky JP',
    icon: '\u{1F98B}',
    color: '#0288d1',
    endpoint: '/api/data/bluesky-jetstream-jp',
    category: 'Social',
  },
  wikipediaJaRecent: {
    name: 'Wikipedia ja',
    icon: '\u{1F4D6}',
    color: '#616161',
    endpoint: '/api/data/wikipedia-ja-recent',
    category: 'Social',
  },
  osmChangesetsJp: {
    name: 'OSM Changesets',
    icon: '\u{1F5FA}',
    color: '#558b2f',
    endpoint: '/api/data/osm-changesets-jp',
    category: 'Social',
  },

  // ── Wave 16: Category-based layers (global) ────────────────────────
  research: {
    name: 'Research & Academia',
    icon: '\u{1F393}',
    color: '#5c6bc0',
    endpoint: '/api/data/research',
    category: 'Research',
  },
  financeMarkets: {
    name: 'Financial Markets',
    icon: '\u{1F4B9}',
    color: '#2e7d32',
    endpoint: '/api/data/finance',
    category: 'Economy',
  },
  legalCourts: {
    name: 'Legal & Courts',
    icon: '\u{2696}',
    color: '#5d4037',
    endpoint: '/api/data/legal',
    category: 'Government',
  },
  lawEnforcement: {
    name: 'Law Enforcement',
    icon: '\u{1F46E}',
    color: '#1a237e',
    endpoint: '/api/data/law-enforcement',
    category: 'Crime',
  },
  threatIntel: {
    name: 'Threat Intelligence',
    icon: '\u{1F6A8}',
    color: '#b71c1c',
    endpoint: '/api/data/threat-intel',
    category: 'Cyber',
  },
  mediaNews: {
    name: 'Media & News',
    icon: '\u{1F4F0}',
    color: '#263238',
    endpoint: '/api/data/media-news',
    category: 'Social',
  },
  investigationTools: {
    name: 'Investigation Tools',
    icon: '\u{1F50D}',
    color: '#4e342e',
    endpoint: '/api/data/investigation',
    category: 'Intelligence',
  },
  politicsParliament: {
    name: 'Politics & Parliament',
    icon: '\u{1F3DB}',
    color: '#880e4f',
    endpoint: '/api/data/politics',
    category: 'Government',
  },
  disasterResponse: {
    name: 'Disaster Response',
    icon: '\u{1F198}',
    color: '#e65100',
    endpoint: '/api/data/disaster',
    category: 'Safety',
  },
  aviationData: {
    name: 'Aviation',
    icon: '\u{2708}',
    color: '#1565c0',
    endpoint: '/api/data/aviation',
    category: 'Transport',
  },
  maritimeData: {
    name: 'Maritime Data',
    icon: '\u{2693}',
    color: '#004d40',
    endpoint: '/api/data/maritime-data',
    category: 'Ocean',
  },
  labourEmployment: {
    name: 'Labour & Employment',
    icon: '\u{1F477}',
    color: '#ef6c00',
    endpoint: '/api/data/labour',
    category: 'Economy',
  },
  commerceTrade: {
    name: 'Commerce & Trade',
    icon: '\u{1F4E6}',
    color: '#00695c',
    endpoint: '/api/data/commerce',
    category: 'Economy',
  },
  publicRegistries: {
    name: 'Public Registries',
    icon: '\u{1F4CB}',
    color: '#37474f',
    endpoint: '/api/data/registries',
    category: 'Government',
  },
  aidHumanitarian: {
    name: 'Aid & Humanitarian',
    icon: '\u{2764}',
    color: '#c62828',
    endpoint: '/api/data/aid',
    category: 'Safety',
  },
  demographicsSociety: {
    name: 'Demographics & Society',
    icon: '\u{1F465}',
    color: '#6a1b9a',
    endpoint: '/api/data/demographics',
    category: 'Statistics',
  },
  internetInfra: {
    name: 'Internet Infrastructure',
    icon: '\u{1F310}',
    color: '#00897b',
    endpoint: '/api/data/internet',
    category: 'Telecom',
  },
  regulatoryEnforcement: {
    name: 'Regulatory & Enforcement',
    icon: '\u{1F4DC}',
    color: '#4527a0',
    endpoint: '/api/data/regulatory',
    category: 'Government',
  },
  constructionLand: {
    name: 'Construction & Land',
    icon: '\u{1F3D7}',
    color: '#ff8f00',
    endpoint: '/api/data/construction',
    category: 'Infrastructure',
  },
  webcamsGlobal: {
    name: 'Webcams',
    icon: '\u{1F4F7}',
    color: '#7b1fa2',
    endpoint: '/api/data/webcams',
    category: 'Mapping',
  },
  technologyData: {
    name: 'Technology',
    icon: '\u{1F4BB}',
    color: '#0097a7',
    endpoint: '/api/data/technology',
    category: 'Industry',
  },
  spaceEvents: {
    name: 'Space Events',
    icon: '\u{1F680}',
    color: '#311b92',
    endpoint: '/api/data/space-events',
    category: 'Satellite',
  },

  // ── Wave 16: Japan-specific layers ─────────────────────────────────
  jmaWeatherData: {
    name: 'JMA Weather',
    icon: '\u{1F324}',
    color: '#42a5f5',
    endpoint: '/api/data/jma-weather-data',
    category: 'Environment',
  },
  jmaSeismicData: {
    name: 'JMA Seismic',
    icon: '\u{1F30B}',
    color: '#e53935',
    endpoint: '/api/data/jma-seismic-data',
    category: 'Environment',
  },
  jmaOceanData: {
    name: 'JMA Ocean',
    icon: '\u{1F30A}',
    color: '#0277bd',
    endpoint: '/api/data/jma-ocean-data',
    category: 'Ocean',
  },
  jmaHazardData: {
    name: 'JMA Hazard',
    icon: '\u{26A0}',
    color: '#ff6f00',
    endpoint: '/api/data/jma-hazard-data',
    category: 'Safety',
  },
  estatData: {
    name: 'e-Stat Statistics',
    icon: '\u{1F4CA}',
    color: '#3949ab',
    endpoint: '/api/data/estat-data',
    category: 'Statistics',
  },
  mlitData: {
    name: 'MLIT Infrastructure',
    icon: '\u{1F3D7}',
    color: '#6d4c41',
    endpoint: '/api/data/mlit-data',
    category: 'Infrastructure',
  },
  resasData: {
    name: 'RESAS Regional',
    icon: '\u{1F4C8}',
    color: '#00897b',
    endpoint: '/api/data/resas-data',
    category: 'Statistics',
  },
  jpPowerGrid: {
    name: 'JP Power Grid',
    icon: '\u{26A1}',
    color: '#f9a825',
    endpoint: '/api/data/jp-power-grid',
    category: 'Infrastructure',
  },
  jpCorporateFilings: {
    name: 'JP Corporate Filings',
    icon: '\u{1F4C4}',
    color: '#1b5e20',
    endpoint: '/api/data/jp-corporate-filings',
    category: 'Economy',
  },
  jpGovtData: {
    name: 'JP Government Data',
    icon: '\u{1F3DB}',
    color: '#4a148c',
    endpoint: '/api/data/jp-govt-data',
    category: 'Government',
  },
  jpSocialMedia: {
    name: 'JP Social Media',
    icon: '\u{1F4AC}',
    color: '#1976d2',
    endpoint: '/api/data/jp-social-media',
    category: 'Social',
  },
  jpCyberRecon: {
    name: 'JP Cyber Recon',
    icon: '\u{1F575}',
    color: '#263238',
    endpoint: '/api/data/jp-cyber-recon',
    category: 'Cyber',
  },
  jpSatelliteImagery: {
    name: 'JP Satellite',
    icon: '\u{1F6F0}',
    color: '#1565c0',
    endpoint: '/api/data/jp-satellite-imagery',
    category: 'Satellite',
  },
  jpTransportData: {
    name: 'JP Transport Data',
    icon: '\u{1F689}',
    color: '#00695c',
    endpoint: '/api/data/jp-transport-data',
    category: 'Transport',
  },
  jpHealthData: {
    name: 'JP Health',
    icon: '\u{1F3E5}',
    color: '#c62828',
    endpoint: '/api/data/jp-health-data',
    category: 'Health',
  },
  jpGeoReference: {
    name: 'JP Geographic Reference',
    icon: '\u{1F5FA}',
    color: '#33691e',
    endpoint: '/api/data/jp-geo-reference',
    category: 'Mapping',
  },
  jpLocalNews: {
    name: 'JP Local News (Keizai)',
    icon: '\u{1F5DE}',
    color: '#37474f',
    endpoint: '/api/data/jp-local-news',
    category: 'Social',
  },
  jpArchives: {
    name: 'JP Digital Archives',
    icon: '\u{1F4DA}',
    color: '#795548',
    endpoint: '/api/data/jp-archives',
    category: 'Research',
  },
  jpWekoRepos: {
    name: 'JP University Repos',
    icon: '\u{1F393}',
    color: '#5e35b1',
    endpoint: '/api/data/jp-weko-repos',
    category: 'Research',
  },
  jpSearchCultural: {
    name: 'Japan Search Cultural',
    icon: '\u{1F3AD}',
    color: '#ad1457',
    endpoint: '/api/data/jp-search-cultural',
    category: 'Culture',
  },
  jpEstatDashboard: {
    name: 'e-Stat Dashboard',
    icon: '\u{1F4CA}',
    color: '#283593',
    endpoint: '/api/data/jp-estat-dashboard',
    category: 'Statistics',
  },
  jpBojData: {
    name: 'Bank of Japan',
    icon: '\u{1F3E6}',
    color: '#004d40',
    endpoint: '/api/data/jp-boj-data',
    category: 'Economy',
  },
  jpJpxMarkets: {
    name: 'JPX Markets',
    icon: '\u{1F4B9}',
    color: '#0d47a1',
    endpoint: '/api/data/jp-jpx-markets',
    category: 'Economy',
  },
  jpMlitGeo: {
    name: 'MLIT Geospatial',
    icon: '\u{1F5FA}',
    color: '#4e342e',
    endpoint: '/api/data/jp-mlit-geo',
    category: 'Infrastructure',
  },
  jpMediaFeeds: {
    name: 'JP Media Feeds',
    icon: '\u{1F4F0}',
    color: '#212121',
    endpoint: '/api/data/jp-media-feeds',
    category: 'Social',
  },
  jpCiniiResearch: {
    name: 'CiNii Research',
    icon: '\u{1F4D6}',
    color: '#1a237e',
    endpoint: '/api/data/jp-cinii-research',
    category: 'Research',
  },
  jpNdlData: {
    name: 'National Diet Library',
    icon: '\u{1F3DB}',
    color: '#311b92',
    endpoint: '/api/data/jp-ndl-data',
    category: 'Research',
  },
  jpGovtPivots: {
    name: 'JP Government Pivots',
    icon: '\u{1F4CB}',
    color: '#6a1b9a',
    endpoint: '/api/data/jp-govt-pivots',
    category: 'Government',
  },
  jpPoliceData: {
    name: 'JP Police & Crime',
    icon: '\u{1F6A8}',
    color: '#1a237e',
    endpoint: '/api/data/jp-police-data',
    category: 'Crime',
  },
  jpFinancePivots: {
    name: 'JP Finance Pivots',
    icon: '\u{1F4B0}',
    color: '#1b5e20',
    endpoint: '/api/data/jp-finance-pivots',
    category: 'Economy',
  },
  jpMunicipalData: {
    name: 'JP Municipal Data',
    icon: '\u{1F3E2}',
    color: '#7b1fa2',
    endpoint: '/api/data/jp-municipal-data',
    category: 'Government',
  },
  jpBusinessData: {
    name: 'JP Business Registry',
    icon: '\u{1F4BC}',
    color: '#00695c',
    endpoint: '/api/data/jp-business-data',
    category: 'Economy',
  },
  jpPowerUtilities: {
    name: 'JP Power Utilities',
    icon: '\u{26A1}',
    color: '#e65100',
    endpoint: '/api/data/jp-power-utilities',
    category: 'Infrastructure',
  },
  jpSafecast: {
    name: 'JP Safecast Radiation',
    icon: '\u{2622}',
    color: '#76ff03',
    endpoint: '/api/data/jp-safecast',
    category: 'Environment',
  },
  jpCamDiscovery: {
    name: 'JP Camera Discovery',
    icon: '\u{1F4F7}',
    color: '#ab47bc',
    endpoint: '/api/data/jp-cam-discovery',
    category: 'Cyber',
  },
  jpBbsForums: {
    name: 'JP BBS & Forums',
    icon: '\u{1F4AC}',
    color: '#ff6f00',
    endpoint: '/api/data/jp-bbs-forums',
    category: 'Social',
  },
  jpManholeSakura: {
    name: 'JP Landmarks',
    icon: '\u{1F338}',
    color: '#f06292',
    endpoint: '/api/data/jp-manhole-sakura',
    category: 'Culture',
  },
  jpJpcert: {
    name: 'JPCERT Alerts',
    icon: '\u{1F6A8}',
    color: '#d50000',
    endpoint: '/api/data/jp-jpcert',
    category: 'Cyber',
  },
  jpPeeringdb: {
    name: 'JP PeeringDB',
    icon: '\u{1F517}',
    color: '#37474f',
    endpoint: '/api/data/jp-peeringdb',
    category: 'Telecom',
  },
  jpOpenalex: {
    name: 'OpenAlex JP Funders',
    icon: '\u{1F4B5}',
    color: '#4527a0',
    endpoint: '/api/data/jp-openalex',
    category: 'Research',
  },

  // ── Wave 16: Brought-back sources ──────────────────────────────────
  googleTrendsJp: {
    name: 'Google Trends (Japan)',
    icon: '\u{1F4C8}',
    color: '#4285f4',
    endpoint: '/api/data/jp-google-trends',
    category: 'Social',
  },
  wikimediaCommonsJp: {
    name: 'Wikimedia Commons (Japan)',
    icon: '\u{1F4F7}',
    color: '#006699',
    endpoint: '/api/data/jp-wikimedia-photos',
    category: 'Culture',
  },
};

export const LAYER_CATEGORIES = [
  'Environment',
  'Ocean',
  'Transport',
  'Safety',
  'Health',
  'Economy',
  'Statistics',
  'Government',
  'Defense',
  'Industry',
  'Telecom',
  'Satellite',
  'Tourism',
  'Culture',
  'Food',
  'Agriculture',
  'Crime',
  'Wildlife',
  'Social',
  'Marketplace',
  'Cyber',
  'Infrastructure',
  'Mapping',
  'Intelligence',
  'Research',
];

export { LAYER_DEFINITIONS };
