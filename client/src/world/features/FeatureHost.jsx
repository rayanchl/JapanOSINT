/**
 * Mounts every world map feature over the MapLibre map. Each feature owns its
 * own file and subscribes to the map itself. To intercept a feature click before
 * MapPopup opens, listen for the cancelable window event 'japanosint:featureclick'
 * (detail: { feature, layerType, lngLat }) and call event.preventDefault().
 */
import cameraPreviews from './cameraPreviews.jsx';
import cameraWall from './cameraWall.jsx';
import rainRadar from './rainRadar.jsx';
import windLayer from './windLayer.jsx';
import liveClouds from './liveClouds.jsx';
import quakeFx from './quakeFx.jsx';
import regionDossier from './regionDossier.jsx';
import aircraftCard from './aircraftCard.jsx';
import satelliteAltitude from './satelliteAltitude.jsx';

const FEATURES = [cameraPreviews, cameraWall, rainRadar, windLayer, liveClouds, quakeFx, regionDossier, aircraftCard, satelliteAltitude];

export default function FeatureHost({ map, mapReady, layers, layerData }) {
  if (!map || !mapReady) return null;
  return FEATURES.map((Feature, i) => (
    <Feature key={i} map={map} mapReady={mapReady} layers={layers} layerData={layerData} />
  ));
}
