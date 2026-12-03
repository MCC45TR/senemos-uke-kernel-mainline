# Fitted camera calibration cells

The fitted front and rear camera nodes reference their white-balance and
lens-shading NVMEM cells. The rear node also references the phase-detect
cell. The front provider must match the existing read-only DT identity.
Both providers retain their root-only attribute policy and the rear focus
cell keeps its existing phandle and extent.

Apply this layer after the fitted rear lens and binned capture mode layers.
