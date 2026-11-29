/* Verified-live us_local sources (60), part 1.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"
#include "_vjson_idkeys.inc"

/* ArcGIS rows in this file: `orderByFields=<the layer's own objectIdField>
 * ASC` (2026-11-07). These walk on `resultOffset` (geojson_emit_paged's
 * mechanism 1, on the server's own exceededTransferLimit) with no order
 * clause, and ArcGIS promises no stable order without one. The field was READ
 * per layer from `<layer>?f=json` (objectIdField, else the esriFieldTypeOID
 * field — spellings here include OBJECTID, objectid, FID, OBJECTID_1, ObjectId,
 * oid, RowID), every layer declares supportsOrderBy, and the sorted query was
 * asked once (resultRecordCount=3 at offsets 0 and 3): HTTP 200, no error
 * body, pages disjoint. This is STABILISING, not a recovery — no record was
 * measured lost without it. */
VGEO(nam_ags_metro_transportation_network_tnet_in_king_county_for, "nam-ags-metro-transportation-network-tnet-in-king-county-for", "Metro Transportation Network (TNET) in King County for Car Mode — CAR Mode from Transportation Network", "Metro Transportation Network (TNET) in King County for Car Mode — CAR Mode from Transportation Network",
  "us_local", "transport",
  "https://services.arcgis.com/Ej0PsM5Aw677QF1W/arcgis/rest/services/TRANS_NETWORK_CAR_LINE_1460/FeatureServer/0/query?where=1%3D1&outFields=*&outSR=4326&f=geojson&resultRecordCount=500&orderByFields=OBJECTID%20ASC",
  "en", "[\"usa\",\"transport\",\"gis\",\"arcgis\"]", 21600,
  "ArcGIS FeatureServer layer 'CAR Mode from Transportation Network' from the 'Metro Transportation Network (TNET) in King County for Car Mode' service, GeoJSON with per-feature geometry.");

VGEO(nam_ags_nibrs_group_a_crime_data_nibrs_group_a_crime_data, "nam-ags-nibrs-group-a-crime-data-nibrs-group-a-crime-data", "NIBRS Group A Crime Data — NIBRS Group A Crime Data", "NIBRS Group A Crime Data — NIBRS Group A Crime Data",
  "us_local", "crime",
  "https://services1.arcgis.com/UWYHeuuJISiGmgXx/arcgis/rest/services/NIBRS_GroupA_Crime_Data/FeatureServer/0/query?where=1%3D1&outFields=*&outSR=4326&f=geojson&resultRecordCount=500&orderByFields=RowID%20ASC",
  "en", "[\"usa\",\"crime\",\"gis\",\"arcgis\"]", 86400,
  "ArcGIS FeatureServer layer 'NIBRS Group A Crime Data' from the 'NIBRS Group A Crime Data' service, GeoJSON with per-feature geometry.");

VGEO(nam_ags_road_centerlines_road_centerlines, "nam-ags-road-centerlines-road-centerlines", "Road Centerlines — Road Centerlines", "Road Centerlines — Road Centerlines",
  "us_local", "transport",
  "https://services3.arcgis.com/AcvBA1fcgucsFQvO/arcgis/rest/services/Road_Centerlines/FeatureServer/0/query?where=1%3D1&outFields=*&outSR=4326&f=geojson&resultRecordCount=500&orderByFields=objectid%20ASC",
  "en", "[\"usa\",\"transport\",\"gis\",\"arcgis\"]", 21600,
  "ArcGIS FeatureServer layer 'Road Centerlines' from the 'Road Centerlines' service, GeoJSON with per-feature geometry.");

/* Registry sweep 2026-10-22: 2616 of 10000 records a run collapsed onto a uid
   already written (26.2%). VJSON/VGEO's id precedence list finds no field in
   this Socrata record, so it fell back and keyed on content. Measured over two
   pages before the key was touched: 1,000 of 1,000 distinct — the service-request number. */
VJSON_IDKEYS(nam_austin_311, "nam-austin-311", "City of Austin — 311 unified data", "City of Austin — 311 unified data",
  "us_local", "opendata",
  "https://data.austintexas.gov/resource/xwdj-i9he.json?$limit=500&$order=:id",
  "",
  "en", "[\"usa\",\"tx\",\"311\",\"opendata\"]", 3600,
  "Austin 311 service requests with department, method received, status and location.",
  "sr_number");

VJSON(nam_austin_crime_reports, "nam-austin-crime-reports", "City of Austin — police crime reports", "City of Austin — police crime reports",
  "us_local", "crime",
  "https://data.austintexas.gov/resource/fdj4-gpfu.json?$limit=500&$order=:id",
  "",
  "en", "[\"usa\",\"tx\",\"crime\",\"police\"]", 21600,
  "Austin Police Department incident reports with UCR category, clearance status and location.");

VGEO(nam_bloomington_in_nuisance_complaints, "nam-bloomington-in-nuisance-complaints", "City of Bloomington, Indiana — Nuisance Complaints", "City of Bloomington, Indiana — Nuisance Complaints",
  "us_local", "opendata",
  "https://data.bloomington.in.gov/resource/8mur-twyk.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"in\",\"opendata\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Bloomington, Indiana: Nuisance Complaints, one JSON record per row.");

VGEO(nam_brla_street_lighting, "nam-brla-street-lighting", "City of Baton Rouge — Street Lighting", "City of Baton Rouge — Street Lighting",
  "us_local", "transport",
  "https://data.brla.gov/resource/nbzj-v92f.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"la\",\"transport\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Baton Rouge: Street Lighting, one JSON record per row.");

VGEO(nam_cambridgema_asbestos_removal_permits, "nam-cambridgema-asbestos-removal-permits", "City of Cambridge, Massachusetts — Asbestos Removal Permits", "City of Cambridge, Massachusetts — Asbestos Removal Permits",
  "us_local", "economy",
  "https://data.cambridgema.gov/resource/jrxr-y9ty.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"ma\",\"economy\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Cambridge, Massachusetts: Asbestos Removal Permits, one JSON record per row.");

VGEO(nam_cambridgema_commonwealth_connect_service_requests, "nam-cambridgema-commonwealth-connect-service-requests", "City of Cambridge, Massachusetts — Commonwealth Connect Service Requests", "City of Cambridge, Massachusetts — Commonwealth Connect Service Requests",
  "us_local", "opendata",
  "https://data.cambridgema.gov/resource/2z9k-mv9g.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"ma\",\"opendata\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Cambridge, Massachusetts: Commonwealth Connect Service Requests, one JSON record per row.");

VGEO(nam_cambridgema_medical_events, "nam-cambridgema-medical-events", "City of Cambridge, Massachusetts — Medical Events", "City of Cambridge, Massachusetts — Medical Events",
  "us_local", "opendata",
  "https://data.cambridgema.gov/resource/4hgq-4f2b.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"ma\",\"opendata\",\"opendata\"]", 3600,
  "Socrata open-data feed from City of Cambridge, Massachusetts: Medical Events, one JSON record per row.");

VGEO(nam_cambridgema_police_department_crash_data_historical, "nam-cambridgema-police-department-crash-data-historical", "City of Cambridge, Massachusetts — Police Department Crash Data - Historical", "City of Cambridge, Massachusetts — Police Department Crash Data - Historical",
  "us_local", "crime",
  "https://data.cambridgema.gov/resource/ybny-g9cv.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"ma\",\"crime\",\"opendata\"]", 86400,
  "Socrata open-data feed from City of Cambridge, Massachusetts: Police Department Crash Data - Historical, one JSON record per row.");

VGEO(nam_cambridgema_sprinkler_and_standpipe_permits, "nam-cambridgema-sprinkler-and-standpipe-permits", "City of Cambridge, Massachusetts — Sprinkler and Standpipe Permits", "City of Cambridge, Massachusetts — Sprinkler and Standpipe Permits",
  "us_local", "economy",
  "https://data.cambridgema.gov/resource/c552-ny5k.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"ma\",\"economy\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Cambridge, Massachusetts: Sprinkler and Standpipe Permits, one JSON record per row.");

/* Registry sweep 2026-10-22: 1489 of 10000 records a run collapsed onto a uid
   already written (14.9%). VJSON/VGEO's id precedence list finds no field in
   this Socrata record, so it fell back and keyed on content. Measured over two
   pages before the key was touched: 1,000 of 1,000 distinct — the service-request number. */
VJSON_IDKEYS(nam_chicago_311_requests, "nam-chicago-311-requests", "City of Chicago — 311 service requests (most recent)", "City of Chicago — 311 service requests (most recent)",
  "us_local", "opendata",
  "https://data.cityofchicago.org/resource/v6vf-nfxy.json?$limit=500&$order=created_date%20DESC",
  "",
  "en", "[\"usa\",\"il\",\"311\",\"opendata\"]", 1800,
  "Newest Chicago 311 requests with type, status, ward and coordinates.",
  "sr_number");

VJSON(nam_chicago_building_permits, "nam-chicago-building-permits", "City of Chicago — building permits", "City of Chicago — building permits",
  "us_local", "economy",
  "https://data.cityofchicago.org/resource/ydr8-5enu.json?$limit=500&$order=:id",
  "",
  "en", "[\"usa\",\"il\",\"permits\",\"economy\"]", 21600,
  "Permits issued by the Chicago Department of Buildings with work description and reported cost.");

VJSON(nam_chicago_crimes_recent, "nam-chicago-crimes-recent", "City of Chicago — reported crimes (most recent)", "City of Chicago — reported crimes (most recent)",
  "us_local", "crime",
  "https://data.cityofchicago.org/resource/ijzp-q8t2.json?$limit=500&$order=date%20DESC",
  "",
  "en", "[\"usa\",\"il\",\"crime\",\"police\"]", 3600,
  "Newest Chicago Police incident reports with primary type, arrest flag, beat and block-level location.");

/* Registry sweep 2026-10-22: 2222 of 10000 records a run collapsed onto a uid
   already written (22.2%). VJSON/VGEO's id precedence list finds no field in
   this Socrata record, so it fell back and keyed on content. Measured over two
   pages before the key was touched: 1,000 of 1,000 distinct — the inspection id; a restaurant is inspected many times. */
VJSON_IDKEYS(nam_chicago_food_inspections, "nam-chicago-food-inspections", "City of Chicago — food establishment inspections", "City of Chicago — food establishment inspections",
  "us_local", "health",
  "https://data.cityofchicago.org/resource/4ijn-s7e5.json?$limit=500&$order=:id",
  "",
  "en", "[\"usa\",\"il\",\"health\",\"inspections\"]", 21600,
  "Chicago food inspection outcomes with risk level, violations and facility location.",
  "inspection_id");

/* KEEPS THE CONTENT-HASH FALLBACK DELIBERATELY — measured, changed, REVERTED.
   The registry sweep reads this row COLLISION and the dataset does publish a
   documented row id, so the obvious repair is to declare it. It was declared
   and it made the row WORSE: the id gives 140 collisions where the fallback's
   hash of (title, link, date) gives 78. Chicago's pound records do not carry a
   stable per-vehicle identity, and where a record has none, hashing its content
   separates rows that a weak id merges. So the rule here is the opposite of
   Catalonia's and Colombia's, reached from an identical starting symptom:
   compare the candidate key against the row's CURRENT loss, and keep the
   fallback when it wins. Do not declare an id_keys for this row without
   re-measuring both numbers. */
VJSON(nam_chicago_towed_vehicles, "nam-chicago-towed-vehicles", "City of Chicago — towed vehicles", "City of Chicago — towed vehicles",
  "us_local", "transport",
  "https://data.cityofchicago.org/resource/ygr5-vcbg.json?$limit=500&$order=:id",
  "",
  "en", "[\"usa\",\"il\",\"transport\",\"enforcement\"]", 21600,
  "Vehicles towed by the City of Chicago in the last 90 days with make, colour, plate state and pound.");

/* Registry sweep 2026-10-22: 1894 of 10000 records a run collapsed onto a uid
   already written (18.9%). VJSON/VGEO's id precedence list finds no field in
   this Socrata record, so it fell back and keyed on content. Measured over two
   pages before the key was touched: 1,000 of 1,000 distinct — the crash record id. */
VJSON_IDKEYS(nam_chicago_traffic_crashes, "nam-chicago-traffic-crashes", "City of Chicago — traffic crashes (most recent)", "City of Chicago — traffic crashes (most recent)",
  "us_local", "transport",
  "https://data.cityofchicago.org/resource/85ca-t3if.json?$limit=500&$order=crash_date%20DESC",
  "",
  "en", "[\"usa\",\"il\",\"transport\",\"crashes\"]", 3600,
  "Latest reported Chicago crashes with cause, injuries, lighting and weather conditions.",
  "crash_record_id");

VGEO(nam_cityofchicago_beach_e_coli_predictions, "nam-cityofchicago-beach-e-coli-predictions", "City of Chicago — Beach E. coli Predictions", "City of Chicago — Beach E. coli Predictions",
  "us_local", "opendata",
  "https://data.cityofchicago.org/resource/xvsz-3xcj.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"il\",\"opendata\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Chicago: Beach E. coli Predictions, one JSON record per row.");

VGEO(nam_cityofchicago_beach_lab_data, "nam-cityofchicago-beach-lab-data", "City of Chicago — Beach Lab Data", "City of Chicago — Beach Lab Data",
  "us_local", "opendata",
  "https://data.cityofchicago.org/resource/2ivx-z93u.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"il\",\"opendata\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Chicago: Beach Lab Data, one JSON record per row.");

VGEO(nam_cityofchicago_cdph_environmental_enforcement, "nam-cityofchicago-cdph-environmental-enforcement", "City of Chicago — CDPH Environmental Enforcement", "City of Chicago — CDPH Environmental Enforcement",
  "us_local", "environment",
  "https://data.cityofchicago.org/resource/yqn4-3th2.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"il\",\"environment\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Chicago: CDPH Environmental Enforcement, one JSON record per row.");

/* Registry sweep 2026-10-22: 4085 of 8000 records a run collapsed onto a uid
   already written (51.1%). VJSON/VGEO's id precedence list finds no field in
   this Socrata record, so it fell back and keyed on content. Measured over two
   pages before the key was touched: 800 of 800 distinct — Socrata's own row id. NOT `address`, which a minimal-key search finds unique in one sample and which is per BUILDING on a dataset that reports per YEAR. */
VGEO_IDKEYS(nam_cityofchicago_chicago_energy_benchmarking, "nam-cityofchicago-chicago-energy-benchmarking", "City of Chicago — Chicago Energy Benchmarking", "City of Chicago — Chicago Energy Benchmarking",
  "us_local", "energy",
  "https://data.cityofchicago.org/resource/xq83-jr8c.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"il\",\"energy\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Chicago: Chicago Energy Benchmarking, one JSON record per row.",
  "id+data_year");

VGEO(nam_cityofgainesville_311_service_requests_mygnv, "nam-cityofgainesville-311-service-requests-mygnv", "City of Gainesville, Florida — 311 Service Requests (myGNV)", "City of Gainesville, Florida — 311 Service Requests (myGNV)",
  "us_local", "opendata",
  "https://data.cityofgainesville.org/resource/78uv-94ar.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"fl\",\"opendata\",\"opendata\"]", 3600,
  "Socrata open-data feed from City of Gainesville, Florida: 311 Service Requests (myGNV), one JSON record per row.");

VGEO(nam_cityofgainesville_code_complaints_violations_permits, "nam-cityofgainesville-code-complaints-violations-permits", "City of Gainesville, Florida — Code Complaints, Violations & Permits", "City of Gainesville, Florida — Code Complaints, Violations & Permits",
  "us_local", "economy",
  "https://data.cityofgainesville.org/resource/vu9p-a5f7.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"fl\",\"economy\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Gainesville, Florida: Code Complaints, Violations & Permits, one JSON record per row.");

VGEO(nam_cityofgainesville_gru_customer_reclaimed_water_consumption, "nam-cityofgainesville-gru-customer-reclaimed-water-consumption", "City of Gainesville, Florida — GRU Customer Reclaimed Water Consumption", "City of Gainesville, Florida — GRU Customer Reclaimed Water Consumption",
  "us_local", "environment",
  "https://data.cityofgainesville.org/resource/khkv-62wd.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"fl\",\"environment\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Gainesville, Florida: GRU Customer Reclaimed Water Consumption, one JSON record per row.");

VGEO(nam_cityofgainesville_traffic_crashes, "nam-cityofgainesville-traffic-crashes", "City of Gainesville, Florida — Traffic Crashes", "City of Gainesville, Florida — Traffic Crashes",
  "us_local", "transport",
  "https://data.cityofgainesville.org/resource/iecn-3sxx.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"fl\",\"transport\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Gainesville, Florida: Traffic Crashes, one JSON record per row.");

VGEO(nam_cityofnewyork_nypd_complaint_data_current_year_to_date, "nam-cityofnewyork-nypd-complaint-data-current-year-to-date", "City of New York — NYPD Complaint Data Current (Year To Date)", "City of New York — NYPD Complaint Data Current (Year To Date)",
  "us_local", "opendata",
  "https://data.cityofnewyork.us/resource/5uac-w243.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"ny\",\"opendata\",\"opendata\"]", 3600,
  "Socrata open-data feed from City of New York: NYPD Complaint Data Current (Year To Date), one JSON record per row.");

VGEO(nam_cityofnewyork_nypd_complaint_data_historic, "nam-cityofnewyork-nypd-complaint-data-historic", "City of New York — NYPD Complaint Data Historic", "City of New York — NYPD Complaint Data Historic",
  "us_local", "opendata",
  "https://data.cityofnewyork.us/resource/qgea-i56i.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"ny\",\"opendata\",\"opendata\"]", 86400,
  "Socrata open-data feed from City of New York: NYPD Complaint Data Historic, one JSON record per row.");

VGEO(nam_cityofnewyork_parking_meters_locations_and_status, "nam-cityofnewyork-parking-meters-locations-and-status", "City of New York — Parking Meters Locations and Status", "City of New York — Parking Meters Locations and Status",
  "us_local", "transport",
  "https://data.cityofnewyork.us/resource/693u-uax6.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"ny\",\"transport\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of New York: Parking Meters Locations and Status, one JSON record per row.");

/* Registry sweep 2026-10-22: 191 of 4343 records a run collapsed onto a uid
   already written (4.4%). VJSON/VGEO's id precedence list finds no field in
   this Socrata record, so it fell back and keyed on content. Measured over two
   pages before the key was touched: 776 of 800 distinct — the closure's own id, and 776 is also the sample's WHOLE-record distinctness, so every remaining collapse is the upstream's own byte-identical duplicate. */
VGEO_IDKEYS(nam_cityofnewyork_street_closures_due_to_construction_acti, "nam-cityofnewyork-street-closures-due-to-construction-acti", "City of New York — Street Closures due to Construction Activities by Block", "City of New York — Street Closures due to Construction Activities by Block",
  "us_local", "transport",
  "https://data.cityofnewyork.us/resource/i6b5-j7bu.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"ny\",\"transport\",\"opendata\"]", 1800,
  "Socrata open-data feed from City of New York: Street Closures due to Construction Activities by Block, one JSON record per row.",
  "uniqueid");

VJSON(nam_ckan_wprdc_health, "nam-ckan-wprdc-health", "Western Pennsylvania Regional Data Center — open data catalogue (health datasets)", "Western Pennsylvania Regional Data Center — open data catalogue (health datasets)",
  "us_local", "health",
  "https://data.wprdc.org/api/3/action/package_search?q=health&rows=100&sort=id%20asc",
  "result.results",
  "en", "[\"usa\",\"pa\",\"health\",\"opendata\",\"ckan\"]", 86400,
  "CKAN catalogue query against the Western Pennsylvania Regional Data Center open-data portal covering health datasets.");

VJSON(nam_ckan_wprdc_packages, "nam-ckan-wprdc-packages", "Western Pennsylvania Regional Data Center — open data catalogue (package search)", "Western Pennsylvania Regional Data Center — open data catalogue (package search)",
  "us_local", "opendata",
  "https://data.wprdc.org/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "en", "[\"usa\",\"pa\",\"opendata\",\"opendata\",\"ckan\"]", 86400,
  "CKAN catalogue query against the Western Pennsylvania Regional Data Center open-data portal covering package search.");

VJSON(nam_ckan_wprdc_recent, "nam-ckan-wprdc-recent", "Western Pennsylvania Regional Data Center — open data catalogue (current package list with resources)", "Western Pennsylvania Regional Data Center — open data catalogue (current package list with resources)",
  "us_local", "opendata",
  "https://data.wprdc.org/api/3/action/current_package_list_with_resources?limit=100",
  "result",
  "en", "[\"usa\",\"pa\",\"opendata\",\"opendata\",\"ckan\"]", 86400,
  "CKAN catalogue query against the Western Pennsylvania Regional Data Center open-data portal covering current package list with resources.");

VJSON(nam_cta_alerts_json, "nam-cta-alerts-json", "Chicago Transit Authority — active service alerts", "Chicago Transit Authority — active service alerts",
  "us_local", "transport",
  "https://lapi.transitchicago.com/api/1.0/alerts.aspx?outputType=JSON",
  "ctaalerts.alert",
  "en", "[\"usa\",\"il\",\"transit\",\"transport\"]", 900,
  "CTA rail and bus alerts with impacted services, severity score and event start and end times.");

VJSON(nam_cta_routes_status, "nam-cta-routes-status", "Chicago Transit Authority — rail route status", "Chicago Transit Authority — rail route status",
  "us_local", "transport",
  "https://lapi.transitchicago.com/api/1.0/routes.aspx?outputType=JSON&type=rail",
  "ctaroutes.routeinfo",
  "en", "[\"usa\",\"il\",\"transit\",\"transport\"]", 1800,
  "Current status line per CTA rail route, a one-glance view of which lines are disrupted.");

#include "lib/arcgis_dir.h"

/* nam-dc-arcgis-services: emitted the directory ROOT's "services" array only —
 * 21 services — while its 16 folders hold 428 more (measured 2026-09-14), so
 * "every public DC GIS service" was 5% of them. lib/arcgis_dir.c walks the
 * root and every folder. */
static int run_nam_dc_arcgis_services(const source_ctx *c, intel_sink *s) {
  return arcgis_dir_walk(c, s, "nam-dc-arcgis-services",
                         "https://maps2.dcgis.dc.gov/dcgis/rest/services",
                         "opendata", "en", "[\"usa\",\"dc\",\"gis\",\"arcgis\"]");
}
static const source_def nam_dc_arcgis_services = {
  .id = "nam-dc-arcgis-services", .collector = "us_local",
  .name = "District of Columbia (DC GIS) — ArcGIS service directory",
  .name_ja = "District of Columbia (DC GIS) — ArcGIS service directory",
  .update_interval_sec = 86400, .run = run_nam_dc_arcgis_services,
  .category = "opendata", .type = "api",
  .url = "https://maps2.dcgis.dc.gov/dcgis/rest/services?f=json",
  .description = "Machine-readable index of every public DC GIS map and feature service, root and folders, the entry point for enumerating DC map layers.",
  .layer = NULL, .free_tier = 1 };
REGISTER_SOURCE(nam_dc_arcgis_services);

VGEO(nam_dc_environment_energy_building_energy_benchmarks, "nam-dc-environment-energy-building-energy-benchmarks", "District of Columbia (DC GIS) — Building Energy Benchmarks (Environment Energy)", "District of Columbia (DC GIS) — Building Energy Benchmarks (Environment Energy)",
  "us_local", "environment",
  "https://maps2.dcgis.dc.gov/dcgis/rest/services/DCGIS_DATA/Environment_Energy/MapServer/45/query?where=1%3D1&outFields=*&outSR=4326&f=geojson&resultRecordCount=200&orderByFields=OBJECTID%20ASC",
  "en", "[\"usa\",\"dc\",\"environment\",\"gis\",\"arcgis\"]", 21600,
  "ArcGIS FeatureServer layer from District of Columbia (DC GIS): Building Energy Benchmarks, returned as GeoJSON with per-feature geometry.");

VGEO(nam_dc_environment_energy_building_energy_performance_dat, "nam-dc-environment-energy-building-energy-performance-dat", "District of Columbia (DC GIS) — Building Energy Performance Data (Environment Energy)", "District of Columbia (DC GIS) — Building Energy Performance Data (Environment Energy)",
  "us_local", "environment",
  "https://maps2.dcgis.dc.gov/dcgis/rest/services/DCGIS_DATA/Environment_Energy/MapServer/75/query?where=1%3D1&outFields=*&outSR=4326&f=geojson&resultRecordCount=200&orderByFields=OBJECTID%20ASC",
  "en", "[\"usa\",\"dc\",\"environment\",\"gis\",\"arcgis\"]", 21600,
  "ArcGIS FeatureServer layer from District of Columbia (DC GIS): Building Energy Performance Data, returned as GeoJSON with per-feature geometry.");

VGEO(nam_dc_environment_energy_webmercator_building_energy_ben, "nam-dc-environment-energy-webmercator-building-energy-ben", "District of Columbia (DC GIS) — Building Energy Benchmarks (Environment Energy WebMercator)", "District of Columbia (DC GIS) — Building Energy Benchmarks (Environment Energy WebMercator)",
  "us_local", "environment",
  "https://maps2.dcgis.dc.gov/dcgis/rest/services/DCGIS_DATA/Environment_Energy_WebMercator/FeatureServer/45/query?where=1%3D1&outFields=*&outSR=4326&f=geojson&resultRecordCount=200&orderByFields=OBJECTID%20ASC",
  "en", "[\"usa\",\"dc\",\"environment\",\"gis\",\"arcgis\"]", 21600,
  "ArcGIS FeatureServer layer from District of Columbia (DC GIS): Building Energy Benchmarks, returned as GeoJSON with per-feature geometry.");

VGEO(nam_dc_environment_energy_webmercator_building_energy_per, "nam-dc-environment-energy-webmercator-building-energy-per", "District of Columbia (DC GIS) — Building Energy Performance Data (Environment Energy WebMercator)", "District of Columbia (DC GIS) — Building Energy Performance Data (Environment Energy WebMercator)",
  "us_local", "environment",
  "https://maps2.dcgis.dc.gov/dcgis/rest/services/DCGIS_DATA/Environment_Energy_WebMercator/FeatureServer/75/query?where=1%3D1&outFields=*&outSR=4326&f=geojson&resultRecordCount=200&orderByFields=OBJECTID%20ASC",
  "en", "[\"usa\",\"dc\",\"environment\",\"gis\",\"arcgis\"]", 21600,
  "ArcGIS FeatureServer layer from District of Columbia (DC GIS): Building Energy Performance Data, returned as GeoJSON with per-feature geometry.");

VGEO(nam_dc_floodmap_zoning_districts, "nam-dc-floodmap-zoning-districts", "District of Columbia (DC GIS) — Zoning Districts (floodmap)", "District of Columbia (DC GIS) — Zoning Districts (floodmap)",
  "us_local", "opendata",
  "https://maps2.dcgis.dc.gov/dcgis/rest/services/DCGIS_APPS/floodmap/MapServer/2/query?where=1%3D1&outFields=*&outSR=4326&f=geojson&resultRecordCount=200&orderByFields=OBJECTID%20ASC",
  "en", "[\"usa\",\"dc\",\"opendata\",\"gis\",\"arcgis\"]", 86400,
  "ArcGIS FeatureServer layer from District of Columbia (DC GIS): Zoning Districts, returned as GeoJSON with per-feature geometry.");

VGEO(nam_dc_zoning_dcgis_zoningply, "nam-dc-zoning-dcgis-zoningply", "District of Columbia (DC GIS) — DCGIS.ZoningPly (Zoning)", "District of Columbia (DC GIS) — DCGIS.ZoningPly (Zoning)",
  "us_local", "opendata",
  "https://maps2.dcgis.dc.gov/dcgis/rest/services/Zoning/MapServer/0/query?where=1%3D1&outFields=*&outSR=4326&f=geojson&resultRecordCount=200&orderByFields=OBJECTID%20ASC",
  "en", "[\"usa\",\"dc\",\"opendata\",\"gis\",\"arcgis\"]", 86400,
  "ArcGIS FeatureServer layer from District of Columbia (DC GIS): DCGIS.ZoningPly, returned as GeoJSON with per-feature geometry.");

VGEO(nam_dc_zoning_webmercator_dcgis_zoningply, "nam-dc-zoning-webmercator-dcgis-zoningply", "District of Columbia (DC GIS) — DCGIS.ZoningPly (Zoning WebMercator)", "District of Columbia (DC GIS) — DCGIS.ZoningPly (Zoning WebMercator)",
  "us_local", "opendata",
  "https://maps2.dcgis.dc.gov/dcgis/rest/services/Zoning_WebMercator/MapServer/0/query?where=1%3D1&outFields=*&outSR=4326&f=geojson&resultRecordCount=200&orderByFields=OBJECTID%20ASC",
  "en", "[\"usa\",\"dc\",\"opendata\",\"gis\",\"arcgis\"]", 86400,
  "ArcGIS FeatureServer layer from District of Columbia (DC GIS): DCGIS.ZoningPly, returned as GeoJSON with per-feature geometry.");

VGEO(nam_honolulu_agricultural_land_use_polygons, "nam-honolulu-agricultural-land-use-polygons", "City and County of Honolulu — Agricultural Land Use Polygons", "City and County of Honolulu — Agricultural Land Use Polygons",
  "us_local", "opendata",
  "https://data.honolulu.gov/resource/v2dw-njrw.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"hi\",\"opendata\",\"opendata\"]", 21600,
  "Socrata open-data feed from City and County of Honolulu: Agricultural Land Use Polygons, one JSON record per row.");

VGEO(nam_honolulu_bus_stop_locations, "nam-honolulu-bus-stop-locations", "City and County of Honolulu — Bus Stop Locations", "City and County of Honolulu — Bus Stop Locations",
  "us_local", "transport",
  "https://data.honolulu.gov/resource/yczt-gks6.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"hi\",\"transport\",\"opendata\"]", 21600,
  "Socrata open-data feed from City and County of Honolulu: Bus Stop Locations, one JSON record per row.");

VGEO(nam_kcmo_kcmo_food_permits, "nam-kcmo-kcmo-food-permits", "Kansas City, Missouri — KCMO Food Permits", "Kansas City, Missouri — KCMO Food Permits",
  "us_local", "economy",
  "https://data.kcmo.org/resource/sz9c-c5ux.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"mo\",\"economy\",\"opendata\"]", 21600,
  "Socrata open-data feed from Kansas City, Missouri: KCMO Food Permits, one JSON record per row.");

VJSON(nam_la_311_requests, "nam-la-311-requests", "City of Los Angeles — 311 service requests", "City of Los Angeles — 311 service requests",
  "us_local", "opendata",
  "https://data.lacity.org/resource/b7dx-7gc3.json?$limit=500",
  "",
  "en", "[\"usa\",\"ca\",\"311\",\"opendata\"]", 3600,
  "Los Angeles MyLA311 requests with type, council district, status and coordinates.");

/* Registry sweep 2026-10-22: 2821 of 10000 records a run collapsed onto a uid
   already written (28.2%). VJSON/VGEO's id precedence list finds no field in
   this Socrata record, so it fell back and keyed on content. Measured over two
   pages before the key was touched: 1,000 of 1,000 distinct — LAPD's division-of-records number, the dataset's documented row id. */
VJSON_IDKEYS(nam_la_crime_recent, "nam-la-crime-recent", "City of Los Angeles — crime reports (2020 onward)", "City of Los Angeles — crime reports (2020 onward)",
  "us_local", "crime",
  "https://data.lacity.org/resource/2nrs-mtv8.json?$limit=500&$order=:id",
  "",
  "en", "[\"usa\",\"ca\",\"crime\",\"police\"]", 21600,
  "LAPD crime reports with offence code, victim demographics, weapon and reporting district.",
  "dr_no");

VGEO(nam_lacity_energy_and_water_use_municipal_buildings, "nam-lacity-energy-and-water-use-municipal-buildings", "City of Los Angeles — Energy and Water Use - Municipal Buildings", "City of Los Angeles — Energy and Water Use - Municipal Buildings",
  "us_local", "environment",
  "https://data.lacity.org/resource/8m62-bye6.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"ca\",\"environment\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Los Angeles: Energy and Water Use - Municipal Buildings, one JSON record per row.");

VJSON(nam_mbta_alerts, "nam-mbta-alerts", "MBTA — service alerts", "MBTA — service alerts",
  "us_local", "transport",
  "https://api-v3.mbta.com/alerts?page%5Blimit%5D=100",
  "data",
  "en", "[\"usa\",\"ma\",\"transit\",\"transport\"]", 900,
  "Live MBTA service alerts for Boston subway, bus, commuter rail and ferry, with affected routes and effective windows.");

VJSON(nam_mbta_facilities, "nam-mbta-facilities", "MBTA — station facilities", "MBTA — station facilities",
  "us_local", "transport",
  "https://api-v3.mbta.com/facilities?page%5Blimit%5D=100",
  "data",
  "en", "[\"usa\",\"ma\",\"transit\",\"transport\"]", 86400,
  "MBTA elevators, escalators, parking and other station facilities, the reference set for outage alerts.");

VJSON(nam_mbta_lines, "nam-mbta-lines", "MBTA — line registry", "MBTA — line registry",
  "us_local", "transport",
  "https://api-v3.mbta.com/lines?page%5Blimit%5D=100",
  "data",
  "en", "[\"usa\",\"ma\",\"transit\",\"transport\"]", 86400,
  "MBTA line groupings that aggregate related routes for service-status reporting.");

VJSON(nam_mbta_routes, "nam-mbta-routes", "MBTA — route registry", "MBTA — route registry",
  "us_local", "transport",
  "https://api-v3.mbta.com/routes?page%5Blimit%5D=100",
  "data",
  "en", "[\"usa\",\"ma\",\"transit\",\"transport\"]", 86400,
  "Full MBTA route list with type, colour and direction names, the join key for alerts and vehicles.");

VJSON(nam_mbta_stops, "nam-mbta-stops", "MBTA — stop registry", "MBTA — stop registry",
  "us_local", "transport",
  "https://api-v3.mbta.com/stops?page%5Blimit%5D=100",
  "data",
  "en", "[\"usa\",\"ma\",\"transit\",\"transport\"]", 86400,
  "MBTA stop and station records including latitude, longitude and wheelchair access.");

VJSON(nam_mbta_vehicles, "nam-mbta-vehicles", "MBTA — live vehicle positions", "MBTA — live vehicle positions",
  "us_local", "transport",
  "https://api-v3.mbta.com/vehicles?page%5Blimit%5D=100",
  "data",
  "en", "[\"usa\",\"ma\",\"transit\",\"transport\"]", 900,
  "Real-time MBTA vehicle positions and occupancy status keyed to route and trip.");

VGEO(nam_mesaaz_bikepaths, "nam-mesaaz-bikepaths", "City of Mesa, Arizona — BikePaths", "City of Mesa, Arizona — BikePaths",
  "us_local", "opendata",
  "https://data.mesaaz.gov/resource/hhbt-mddz.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"az\",\"opendata\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Mesa, Arizona: BikePaths, one JSON record per row.");

VGEO(nam_mesaaz_overlay_districts_data, "nam-mesaaz-overlay-districts-data", "City of Mesa, Arizona — Overlay Districts data", "City of Mesa, Arizona — Overlay Districts data",
  "us_local", "opendata",
  "https://data.mesaaz.gov/resource/i2j8-96pm.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"az\",\"opendata\",\"opendata\"]", 86400,
  "Socrata open-data feed from City of Mesa, Arizona: Overlay Districts data, one JSON record per row.");

VGEO(nam_mesaaz_streetcenterline, "nam-mesaaz-streetcenterline", "City of Mesa, Arizona — StreetCenterline", "City of Mesa, Arizona — StreetCenterline",
  "us_local", "opendata",
  "https://data.mesaaz.gov/resource/9hsw-nq4w.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"az\",\"opendata\",\"opendata\"]", 21600,
  "Socrata open-data feed from City of Mesa, Arizona: StreetCenterline, one JSON record per row.");

VGEO(nam_montgomerycountymd_county_well_permits, "nam-montgomerycountymd-county-well-permits", "Montgomery County, Maryland — County Well Permits", "Montgomery County, Maryland — County Well Permits",
  "us_local", "energy",
  "https://data.montgomerycountymd.gov/resource/vddw-tec2.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"md\",\"energy\",\"opendata\"]", 21600,
  "Socrata open-data feed from Montgomery County, Maryland: County Well Permits, one JSON record per row.");

VGEO(nam_montgomerycountymd_crash_reporting_drivers_data, "nam-montgomerycountymd-crash-reporting-drivers-data", "Montgomery County, Maryland — Crash Reporting - Drivers Data", "Montgomery County, Maryland — Crash Reporting - Drivers Data",
  "us_local", "transport",
  "https://data.montgomerycountymd.gov/resource/mmzv-x632.geojson?$limit=400&$order=:id",
  "en", "[\"usa\",\"md\",\"transport\",\"opendata\"]", 21600,
  "Socrata open-data feed from Montgomery County, Maryland: Crash Reporting - Drivers Data, one JSON record per row.");
