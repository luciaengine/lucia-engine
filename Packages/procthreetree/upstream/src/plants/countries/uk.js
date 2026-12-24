import { plant, canopy, bush, flower, grass, plantingCalendar } from './recipe.js'
import { crown } from '../regions.js'
import { simple } from '../profiles.js'
import { plants as bells } from './uk-bells.js'
import { plants as greens } from './uk-greens.js'
import { plants as hedges } from './uk-hedges.js'
import { plants as meadow } from './uk-meadow.js'
import { plants as spires } from './uk-spires.js'
import { plants as umbels } from './uk-umbels.js'
import { plants as orchard } from './uk-orchard.js'
import { plants as pasture } from './uk-pasture.js'
import { plants as vines } from './uk-vines.js'
import { plants as allotment } from './uk-allotment.js'
import { plants as pond } from './uk-pond.js'
import { plants as margins } from './uk-margins.js'
import { plants as parsley } from './uk-parsley.js'
import { plants as mints } from './uk-mints.js'
import { plants as nettles } from './uk-nettles.js'
import { plants as composites } from './uk-composites.js'
import { plants as rosettes } from './uk-rosettes.js'
import { plants as whorls } from './uk-whorls.js'
import { plants as mist } from './uk-mist.js'
import { plants as mustards } from './uk-mustards.js'
import { plants as blades } from './uk-blades.js'
import { plants as legumes } from './uk-legumes.js'
import { plants as towers } from './uk-towers.js'
import { plants as campions } from './uk-campions.js'
import { plants as sunny } from './uk-sunny.js'
import { plants as beds } from './uk-beds.js'

// A planting palette, not a native-range claim. Keep the original UK groups intact.
const wildlifeFarm = [
  ...bells, ...greens, ...hedges, ...meadow, ...spires, ...umbels,
  ...orchard, ...pasture, ...vines, ...allotment, ...pond,
  ...margins, ...parsley, ...mints, ...nettles, ...composites,
  ...rosettes, ...whorls, ...mist, ...mustards, ...blades,
  ...legumes, ...towers, ...campions, ...sunny, ...beds,
].map((p) => ({
  ...p,
  region: 'Wildlife farm',
  traits: p.traits + ' wildlife farm',
}))

// Approximate UK flowering windows (first and last day of the requested months).
// Woody fruiting plants also specify the display period and colour of the ripe fruit.
// prettier-ignore
const windows = {
  1538: [1, 59], 1539: [182, 273], 1540: [121, 243], 1541: [182, 212], 1542: [152, 273],
  1543: [91, 151, 152, 212, '#394584', 2], 1544: [121, 212], 1545: [91, 212], 1546: [121, 212],
  1547: [121, 243], 1548: [121, 243], 1549: [182, 273], 1550: [182, 304], 1551: [213, 304],
  1552: [121, 273], 1553: [121, 212], 1554: [182, 243], 1555: [91, 151], 1556: [60, 151],
  1557: [91, 334], 1558: [121, 181, 244, 314, '#d63363'], 1559: [121, 181, 213, 290, '#322441'],
  1560: [91, 120, 230, 350, '#ff9014'], 1561: [91, 181], 1562: [152, 243], 1563: [152, 243],
  1564: [182, 273], 1565: [182, 243], 1566: [121, 181], 1567: [182, 243], 1568: [182, 273],
  1569: [152, 334], 1570: [121, 243], 1571: [182, 243], 1572: [121, 212], 1573: [32, 120],
  1574: [121, 151], 1575: [182, 304], 1576: [152, 243], 1577: [152, 273], 1578: [152, 273],
  1579: [121, 304], 1580: [91, 243], 1581: [152, 273, 213, 304, '#df4828'], 1582: [182, 243],
  1583: [121, 243], 1584: [152, 273], 1585: [152, 212], 1586: [91, 181], 1587: [60, 212],
  1588: [152, 243], 1589: [121, 212], 1590: [121, 243], 1591: [213, 273], 1592: [152, 273],
  1593: [152, 243], 1594: [152, 273], 1595: [182, 273], 1596: [121, 243], 1597: [121, 273],
  1598: [121, 243], 1599: [121, 181], 1600: [213, 273], 1601: [182, 273], 1602: [121, 243],
  1603: [60, 212], 1604: [121, 273], 1605: [152, 243], 1606: [152, 243], 1607: [152, 212],
  1608: [152, 273], 1609: [152, 273], 1610: [182, 243], 1611: [182, 304], 1612: [182, 273],
  1613: [182, 273], 1614: [152, 273], 1615: [213, 273], 1616: [152, 212], 1617: [121, 212],
  1618: [152, 243], 1619: [152, 243], 1620: [152, 243], 1621: [152, 243], 1622: [152, 243],
  1623: [121, 273], 1624: [152, 273], 1625: [182, 304], 1626: [152, 243], 1627: [91, 181],
  1628: [152, 273], 1629: [121, 273], 1630: [121, 181], 1631: [152, 243], 1632: [182, 273],
  1633: [121, 181], 1634: [182, 273], 1635: [182, 212], 1636: [152, 273], 1637: [91, 181],
  1638: [152, 273], 1639: [182, 273], 1640: [121, 181], 1641: [152, 304], 1642: [152, 273],
  1643: [152, 304], 1644: [121, 243], 1645: [121, 273], 1646: [121, 273], 1647: [121, 181],
  1648: [121, 212], 1649: [182, 243], 1650: [213, 273], 1651: [152, 243], 1652: [152, 243],
  1653: [182, 273], 1654: [152, 273], 1655: [152, 273], 1656: [152, 273], 1657: [91, 181],
  1658: [152, 243], 1659: [182, 243], 1660: [121, 273], 1661: [152, 243], 1662: [60, 243],
  1663: [152, 273], 1664: [121, 243], 1665: [152, 304], 1666: [121, 243], 1667: [91, 273],
  1668: [152, 243], 1669: [60, 334], 1670: [152, 273], 1671: [152, 243], 1672: [60, 151],
  1673: [213, 273], 1674: [121, 304], 1675: [60, 181], 1676: [213, 273], 1677: [32, 151],
  1678: [91, 120], 1679: [152, 243], 1680: [60, 120, 152, 212, '#281b34'], 1681: [91, 243],
  1682: [32, 120], 1683: [152, 273], 1684: [1, 365], 1685: [152, 273], 1686: [152, 212],
  1687: [152, 243], 1688: [182, 273], 1689: [182, 273], 1690: [152, 273],
  1691: [152, 212, 244, 32, '#242133'], 1692: [152, 243], 1693: [91, 151, 169, 219, '#b62c1f'],
  1694: [91, 181, 244, 334, '#211c27'], 1695: [121, 243], 1696: [152, 243],
  1697: [121, 181, 244, 320, '#b43427'], 1698: [121, 273], 1699: [152, 273], 1700: [60, 181],
  1701: [152, 304], 1702: [121, 151, 182, 252, '#4f2137'], 1703: [182, 334],
  1704: [121, 151, 244, 304, '#e7bf46'], 1705: [182, 273], 1706: [121, 181], 1707: [121, 273],
  1708: [121, 273], 1709: [152, 243], 1710: [244, 304], 1711: [121, 212], 1712: [152, 304],
  1713: [182, 304], 1714: [91, 181], 1715: [152, 243], 1716: [152, 243], 1717: [152, 243],
  1718: [213, 304], 1719: [213, 273], 1720: [121, 151, 244, 290, '#bdb447'], 1721: [182, 273],
  1722: [60, 334], 1723: [152, 273], 1724: [152, 212], 1725: [152, 243], 1726: [152, 243],
  1727: [152, 243], 1728: [121, 181], 1729: [91, 181], 1730: [152, 243], 1731: [152, 273],
  1732: [182, 273], 1733: [121, 212], 1734: [152, 304], 1735: [152, 212], 1736: [152, 243],
}
export const farmCalendar = plantingCalendar(wildlifeFarm, windows, {
  1560: '#aba15c', 1702: '#c9d59b', 1704: '#ffdfeb', 1720: '#fffaf0',
})

// prettier-ignore
export const uk = [
  plant(1085, 'Bay Willow', 'Salix pentandra', 'Woodland floor',
    'wetland bog woodland riparian', 'deciduous glossy rounded',
    'Look for a broad crown of upright branches with glossy pointed leaves and a strongly ridged mature trunk.',
    canopy('Broadleaf',[8.964,.312,.194,.538,.817,16,7,.496,.585,.244],
      ['lance',.249,1.392,'#3a6026','#9eaf42'],
      ['fine','#827c73',1.428,.771,.446],
      crown(.74,[.747,.963,.994,.726,.357],.145,1.153),simple(.189,'pointed',11,17))),
  plant(1086, 'Guelder Rose', 'Viburnum opulus', 'Woodland floor',
    'woodland hedge damp streambank', 'deciduous white flowering lobed',
    'Compare the three-lobed leaves with flat clusters of small cream flowers surrounded by larger white marginal florets.',
    bush([3.248,.614,14,.316,'#3c6d2c','#fffef5','bloom','lacecap',.711],{width:.469,lobes:3,depth:.417,tooth:.087},{forks:6,start:.173,twist:.549,bark:'#877264',barkType:'fine'})),
  plant(1087, 'Ramsons', 'Allium ursinum', 'Woodland floor',
    'woodland moist shade groundcover', 'perennial white spring edible',
    'Inspect the broad pointed leaves arising in pairs and the loose umbels of white six-pointed stars.',
    flower(.286,.761,'#477536','#fffefb','starGlobe',14,.14,'#bdc171',7,.552,.121,.784)),
  plant(1088, 'Primrose', 'Primula vulgaris', 'Woodland floor',
    'woodland shade hedge groundcover', 'perennial spring yellow rosette',
    'Look for separate low stems with pale yellow flowers and darker centres above wrinkled basal leaves.',
    flower(.139,.765,'#628632','#fff3ad','primrose',5,.203,'#edab19',9,.488,.157,.558)),
  plant(1089, 'Bell Heather', 'Erica cinerea', 'Heath and meadow',
    'heath moorland dry scrub', 'evergreen magenta bells',
    'Trace the short upright purple flower clusters interspersed with narrow dark leaves over a spreading woody base.',
    bush([.477,.679,17,.258,'#424f2b','#ba3486','bloom','bells',.656],simple(.091,'strap',3),{forks:6,start:.113,bellScale:1.746,bellSpike:true,bark:'#714932',barkType:'fine',twist:.573})),
  plant(1090, 'Common Rock Rose', 'Helianthemum nummularium', 'Heath and meadow',
    'limestone grassland rocky scrub', 'evergreen yellow flowering creeping',
    'Compare the prostrate stems, small paired oval leaves and open five-petalled yellow flowers.',
    bush([.287,.754,13,.267,'#5d7346','#ffdb14','bloom','single',.491],simple(.209,'ellipse',6),{architecture:'prostrate',forks:4,flowerScale:1.336,twist:.62,bark:'#876444',barkType:'scaly'})),
  plant(1091, 'Meadow Buttercup', 'Ranunculus acris', 'Heath and meadow',
    'grassland meadow pasture', 'perennial yellow divided',
    'Check the long slender stems, deeply divided leaves and glossy five-petalled yellow cups.',
    flower(.534,.539,'#527428','#ffdd11','buttercup',5,.058,'#e5a01b',12,.153,.03,.859)),
  plant(1092, 'Sweet Vernal Grass', 'Anthoxanthum odoratum', 'Heath and meadow',
    'grassland meadow pasture', 'perennial tufted golden',
    'Compare the compact tuft, narrow arching blades and short golden spikes on fine, upright stems.',
    grass(.486,.441,'#729146','#b69d48','spike',289,.0071,.565,.116,21,.157)),
  ...wildlifeFarm,
]
