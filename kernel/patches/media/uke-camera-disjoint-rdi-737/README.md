# Disjoint initial CAMSS routes on Uke

The POCO Pad X1 media graph exposes both PHYs through CSID0 and VFE0 first.
The live front pipeline follows that route. The rear PHY also exposes a
separate route through CSID1 and VFE1. List that route first after binding the
rear sensor. Standard media links still expose the full crossbar.

A fixture of the actual link function preserves the 115 modeled graph links
and exercises a failure at each link. The front, rear and test-generator
first choices are covered. Both active streams and their buffer timing still
require physical qualification.
