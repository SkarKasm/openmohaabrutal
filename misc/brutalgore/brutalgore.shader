// Brutal gore (cgame cg_brutalgore.cpp, renderergl1 tr_model.cpp R_Gore_*). No game art: the flesh
// takes its colour from the cgame (raw flesh, dark muscle, bone by how deep it is, and the blood
// runs drawn with it), and the one texture is made by make_brutalgore_pk3.py.

// the wound walls inside a body's bullet holes: lit as the body is, then the cgame's colour
brutalgore/flesh
{
	nopicmip
	cull none
	{
		map $whiteimage
		rgbGen lightingSpherical
	}
	{
		map $whiteimage
		blendFunc GL_DST_COLOR GL_ZERO
		rgbGen vertex
	}
}

// blood soaked into the cloth round a wound: the cloth as it is, darkened and reddened (the
// colours are what to multiply it by, white where the blood hasn't got to)
brutalgore/soak
{
	nopicmip
	polygonOffset
	{
		map $whiteimage
		blendFunc GL_DST_COLOR GL_ZERO
		rgbGen exactVertex
	}
}

// the inside of a wounded body's skin (the body drawn again with its holes cut): only the faces
// turned away from the eye, so through a hole the inside of the body shows dark meat, never
// the world behind it, wherever the wound walls don't cover it
brutalgore/inside
{
	nopicmip
	cull back
	{
		map $whiteimage
		rgbGen const 0.14 0.0085 0.0065
	}
}

// a drop of blood where it landed (cg_marks.c CG_ImpactMarkSimple gives it its colour)
brutalgore/blooddrop
{
	nopicmip
	polygonOffset
	{
		clampmap textures/brutalgore/blooddrop.tga
		blendFunc blend
		rgbGen vertex
		alphaGen vertex
	}
}

// blood in the air (cg_brutalblood.cpp): its own colours, a dark red with a glint, per vertex
brutalgore/bloodrope
{
	nopicmip
	cull none
	{
		map $whiteimage
		blendFunc blend
		rgbGen vertex
		alphaGen vertex
	}
}

// the cloud a bullet throws out of someone (cg_brutalblood.cpp BB_PUFF): torn mist, coloured there
brutalgore/bloodmist
{
	nopicmip
	cull none
	{
		clampmap textures/brutalgore/bloodmist.tga
		blendFunc blend
		rgbGen vertex
		alphaGen vertex
	}
}

// blood spreading on water: over the sea's own layers, some of them blended too (cg_brutalblood.cpp)
brutalgore/bloodwater
{
	nopicmip
	polygonOffset
	cull none
	sort additive
	{
		clampmap textures/brutalgore/bloodmist.tga
		blendFunc blend
		rgbGen vertex
		alphaGen vertex
	}
}

// blood running down a wall, and the pool where it reaches the floor (cg_brutalblood.cpp)
brutalgore/bloodpool
{
	nopicmip
	polygonOffset
	cull none
	{
		clampmap textures/brutalgore/bloodpool.tga
		blendFunc blend
		rgbGen vertex
		alphaGen vertex
	}
}

// (A colour here is written without brackets: with them the renderer drops the whole shader, and
// draws whatever asked for it as if it had none.)

// the sniper kill cam (cg_xray.cpp). The man seen through: the far side of his skin and clothes,
// dark, behind everything in him; his bones and organs, lit by the cgame; and the near side, no
// more than a sheen at its edges
brutalgore/xrayback
{
	nopicmip
	cull back
	{
		map $whiteimage
		blendFunc blend
		rgbGen const 0.055 0.012 0.012
		alphaGen const 0.80
	}
}

brutalgore/xraybone
{
	nopicmip
	cull none
	{
		map $whiteimage
		rgbGen exactVertex
	}
}

brutalgore/xray
{
	nopicmip
	{
		map textures/brutalgore/xray.tga
		blendFunc GL_ONE GL_ONE
		alphaGen oneMinusDot 0.0 0.5
	}
}

// its bullet: a copper jacket with the rifling's marks (make_brutalgore_pk3.py), then the light on it
brutalgore/bullet
{
	nopicmip
	nomipmaps
	cull none
	{
		map textures/brutalgore/bullet.tga
		rgbGen exactVertex
	}
	{
		map $whiteimage
		blendFunc GL_SRC_ALPHA GL_ONE
		rgbGen const 1.0 0.86 0.68
		alphaGen vertex
	}
}

// the air behind it
brutalgore/bullettrail
{
	nopicmip
	cull none
	{
		clampmap textures/brutalgore/bullettrail.tga
		blendFunc blend
		rgbGen vertex
		alphaGen vertex
	}
}

// his rifle going off
brutalgore/muzzleflash
{
	nopicmip
	cull none
	{
		clampmap textures/brutalgore/muzzleflash.tga
		blendFunc GL_SRC_ALPHA GL_ONE
		rgbGen vertex
		alphaGen vertex
	}
}

// it again, faintly, through the bones and the flesh it is in
brutalgore/bulletglow
{
	nopicmip
	cull none
	sort nearest
	{
		map $whiteimage
		blendFunc GL_ONE GL_ONE
		noDepthTest
		rgbGen exactVertex
	}
}

// the VR weapon wheel's silhouettes (cg_drawtools.cpp CG_VRWheel_AddModels): each gun drawn flat in
// the entity's colour, over the world
brutalgore/silhouette
{
	nopicmip
	cull none
	sort nearest
	{
		map $whiteimage
		blendFunc GL_SRC_ALPHA GL_ONE_MINUS_SRC_ALPHA
		rgbGen entity
		alphaGen entity
	}
}

// a rifle scope's lens in VR (cg_vrscope.cpp): what the scope sees, drawn into $scopeview each frame
brutalgore/scopelens
{
	nopicmip
	cull none
	{
		map $scopeview
		rgbGen identity
	}
}
