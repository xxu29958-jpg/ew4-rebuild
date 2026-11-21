"""Resolve national administrations that the strategic master combines or omits."""
from world_national_openings import STARTS

MASTER_TAG = {0:"fra",1:"gbr",2:"aus",3:"rus",4:"pru",5:"spa",6:"tur",7:"chi",8:"usa",
              9:"ned",10:"por",13:"swe",17:"mhr",31:"spa"}
MASTER_TAG.update((state.master,state.tag) for state in STARTS if state.master is not None)
# Scenario-scale outlines, restricted to land by the caller. Seas and coastal port actions stay independent.
ADMINISTRATIONS = {
    "hai":((-74.52,18.08),(-71.79,18.0),(-71.7,18.55),(-71.78,19.82),(-73.40,19.99),(-74.57,18.65)),
    "pap":((11.54,42.36),(12.32,41.25),(13.63,41.38),(13.15,42.1),(13.75,42.89),
           (13.82,43.12),(12.90,43.95),(12.19,43.67),(12.08,43.28),(11.91,42.82)),
    "bur":((93.1,21.7),(95.15,25.68),(97.50,24.45),(98.7,22.2),(98.65,20.0),(97.8,17.25),
           (98.75,15.2),(98.68,12.3),(97.6,15.0),(96.23,16.46),(94.49,15.78),(93.54,18.52)),
    "pie":((8.04,38.86),(9.83,38.86),(9.95,41.36),(8.08,41.36)),
}

# Interior districts where the old master crosses an attested 1805 boundary.
# These are coarse campaign polygons, clipped to land, not survey boundaries.
# None represents a government without a playable seat.
REVISED_DISTRICTS = (
    (None, ((10.28,43.52),(10.70,43.97),(11.43,43.99),(11.89,43.55),
            (11.93,43.19),(11.42,42.88),(11.00,42.77),(10.48,43.06))),  # Etruria
    (None, ((110.13,-7.54),(110.57,-7.62),(110.65,-8.07),(110.08,-8.01))),  # Yogyakarta court
    ("gbr", ((77.06,28.90),(77.62,29.12),(78.35,28.04),(79.27,27.05),
             (80.23,26.52),(80.04,26.18),(78.11,26.96),(77.43,27.79))),  # upper Doab
    ("gbr", ((79.04,28.68),(79.82,28.74),(80.21,28.10),(79.80,27.69),
             (79.17,27.92))),  # Bareilly, ceded by Awadh in 1801
    ("pru", ((16.85,52.81),(18.72,52.99),(20.94,52.57),(21.12,52.23),
             (20.45,51.89),(18.15,51.68),(16.83,52.15))),  # South Prussian interior
)

def inside(x,y,outline):
    hit=False
    a,b=outline[-1]
    for c,d in outline:
        if (b>y)!=(d>y) and x < a+(c-a)*(y-b)/(d-b):
            hit=not hit
        a,b=c,d
    return hit


def administration(source,longitude,latitude):
    for government, outline in REVISED_DISTRICTS:
        if inside(longitude, latitude, outline):
            return government
    if 38.86<=latitude<=43.95 and 8.04<=longitude<=13.82:
        for tag in ("pap","pie"):
            if inside(longitude,latitude,ADMINISTRATIONS[tag]):return tag
    if 12<=latitude<=26 and 93<=longitude<=99 and inside(longitude,latitude,ADMINISTRATIONS["bur"]):return "bur"
    if 18<=latitude<=20 and -74.6<=longitude<=-71.7 and inside(longitude,latitude,ADMINISTRATIONS["hai"]):return "hai"
    if source==26 and longitude<9 and latitude>43:return "fra"
    return MASTER_TAG.get(source)
