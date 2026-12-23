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

// the inside of a wounded body's skin (the body drawn again with its holes cut): only the faces
// turned away from the eye, so through a hole the inside of the body shows dark meat, never
// the world behind it, wherever the wound walls don't cover it
brutalgore/inside
{
	nopicmip
	cull back
	{
		map $whiteimage
		rgbGen const 0.22 0.03 0.03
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
