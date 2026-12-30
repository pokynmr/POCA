-- PocaToPoky.lua: export a POCA project as a package POKY "iz" opens as a new project.
--
-- POCA Copyright (c) 2026, The Regents of The University of Colorado
-- This file is part of POCA and is distributed
-- under the GNU General Public License version 3 (see LICENSE).
--
-- In POCA: File > Export to POKY... and choose where to save; the file name
-- becomes the folder and the POKY project name. Without a window:
--   POKY_EXPORT_DIR=/path/name POCA -b project.cara PocaToPoky.lua
-- (POKY_EXPORT_PROJECT picks the project if the repository holds several.)
-- Then in POKY: File > Import (under Project), and pick <name>/return.tsv.
-- <name>/export-report.txt
-- says what was written and what was left out.
--
-- The package holds the sequence, the shifts of assigned spins, one peak list
-- per spectrum and one UCSF file per spectrum, all with relative paths, so the
-- folder can be moved. Peaks come from the spins of each spin system, matched to
-- the spectrum type, and from the project's peak lists. A peak list goes to its
-- home spectrum. NOESY peaks are only taken from peak lists.
--
-- Limits of the package format: peak labels travel as POKY peak notes; peak
-- colors, amplitudes, volumes and assignment guesses are not exported; one atom
-- has one shift; an atom POKY cannot read back from a peak name (negative
-- residue number, or an atom not starting with H, C, N, Q or M) is written as
-- "?" with the name kept in the peak note.

local givenDir = os.getenv( "POKY_EXPORT_DIR" )
local givenProject = os.getenv( "POKY_EXPORT_PROJECT" )
local notes = {}
local function note( text )
	table.insert( notes, text )
	print( text )
end

local function sortedKeys( t )
	local keys = {}
	for k in pairs( t ) do table.insert( keys, k ) end
	table.sort( keys )
	return keys
end

-- Only ASCII and these exact UTF-8 sequences count as space. "%s" and "%c"
-- follow the C locale, which on macOS also matches bytes inside Korean letters.
local unicodeSpaces = { "\194\133", "\194\160", "\225\154\128", "\226\128\168",
	"\226\128\169", "\226\128\175", "\226\129\159", "\227\128\128" }
for i = 128, 138 do table.insert( unicodeSpaces, "\226\128" .. string.char( i ) ) end

local function plainSpaces( text )
	for _, s in ipairs( unicodeSpaces ) do text = string.gsub( text, s, " " ) end
	return text
end

-- A name POKY accepts: one word without characters that paths cannot hold.
local function word( text, fallback )
	local w = string.gsub( plainSpaces( text or "" ), '[%z\1-\32\127<>:"/\\|%?%*]+', "_" )
	if w == "" then w = fallback end
	return w
end

-- One line of text for the note column of a peak list.
local function oneLine( text )
	local t = string.gsub( plainSpaces( text or "" ), "[%z\1-\32\127]+", " " )
	return ( string.gsub( string.gsub( t, "^ +", "" ), " +$", "" ) )
end

-- POCA writes isotopes as H1, N15; Sparky and POKY as 1H, 15N.
local function nucleus( isotope )
	local element, mass = string.match( isotope, "^(%a+)(%d+)$" )
	if element then return mass .. element end
	return isotope
end

local windows = string.sub( package.config, 1, 1 ) == "\\"

local function makeDir( path )
	if windows then
		os.execute( 'mkdir "' .. string.gsub( path, "/", "\\" ) .. '" 2>nul' )
	else
		os.execute( "mkdir -p '" .. string.gsub( path, "'", "'\\''" ) .. "'" )
	end
end

local function writeFile( path, text )
	local f, err = io.open( path, "wb" )
	if not f then error( "cannot write " .. path .. ": " .. tostring( err ) ) end
	assert( f:write( text ) )
	assert( f:close() )
end

local function copyFile( from, to )
	local source, err = io.open( from, "rb" )
	if not source then error( "cannot read " .. from .. ": " .. tostring( err ) ) end
	local target, why = io.open( to, "wb" )
	if not target then
		source:close()
		error( "cannot write " .. to .. ": " .. tostring( why ) )
	end
	while true do
		local chunk = source:read( 1048576 )
		if not chunk then break end
		assert( target:write( chunk ) )
	end
	source:close()
	assert( target:close() )
end

local function exists( path )
	local f = io.open( path, "rb" )
	if f then f:close() end
	return f ~= nil
end

---------------------------------------------------------------- UCSF

local function int32( n )
	if n < 0 then n = n + 4294967296 end
	return string.char( math.floor( n / 16777216 ) % 256, math.floor( n / 65536 ) % 256,
		math.floor( n / 256 ) % 256, n % 256 )
end

local function float32( x )
	if x == 0 or x ~= x then return "\0\0\0\0" end
	local sign = 0
	if x < 0 then sign = 128; x = -x end
	local m, e = math.frexp( x )
	local mant = math.floor( ( m * 2 - 1 ) * 8388608 + 0.5 )
	e = e + 126
	if mant == 8388608 then mant = 0; e = e + 1 end
	if e <= 0 then return "\0\0\0\0" end
	if e >= 255 then e = 254; mant = 8388607 end
	return string.char( sign + math.floor( e / 2 ), ( e % 2 ) * 128 + math.floor( mant / 65536 ),
		math.floor( mant / 256 ) % 256, mant % 256 )
end

local function fixed( text, length )
	return string.sub( text, 1, length ) .. string.rep( "\0", length - math.min( #text, length ) )
end

-- order[w] is the dimension of spec that becomes UCSF axis w; the last is fastest.
local function writeUcsf( path, spec, order )
	local n = #order
	local axis = {}
	for w = 1, n do
		local d = order[ w ]
		local size = spec:getSampleCount( d )
		local first, last = spec:getPpmRange( d )
		local rf = spec:getRfFreq( d )
		if not rf or rf <= 0 then error( "no spectrometer frequency" ) end
		if size < 2 then error( "a dimension with fewer than two points" ) end
		local width = ( first - last ) / ( size - 1 ) * size
		axis[ w ] = { dim = d, size = size, tile = size, rf = rf,
			width = width, center = first - width / 2 }
	end
	-- Halve the longest tile edge until a tile holds at most 8192 points.
	while true do
		local total, longest = 1, 1
		for w = 1, n do
			total = total * axis[ w ].tile
			if axis[ w ].tile > axis[ longest ].tile then longest = w end
		end
		if total <= 8192 then break end
		axis[ longest ].tile = math.ceil( axis[ longest ].tile / 2 )
	end

	local f, err = io.open( path, "wb" )
	if not f then error( "cannot write " .. path .. ": " .. tostring( err ) ) end
	assert( f:write( fixed( "UCSF NMR", 10 ) .. string.char( n, 1, 0, 2 ) .. string.rep( "\0", 180 - 14 ) ) )
	for w = 1, n do
		local a = axis[ w ]
		assert( f:write( fixed( nucleus( spec:getIsotope( a.dim ) ), 6 ) .. "\0\0" .. int32( a.size ) ..
			int32( a.size ) .. int32( a.tile ) .. float32( a.rf ) ..
			float32( a.width * a.rf ) .. float32( a.center ) .. string.rep( "\0", 128 - 32 ) ) )
	end

	local tiles, tileAt = {}, {}
	for w = 1, n do
		tiles[ w ] = math.ceil( axis[ w ].size / axis[ w ].tile )
		tileAt[ w ] = 0
	end
	local point, offset = {}, {}
	while true do
		local out = {}
		for w = 1, n do offset[ w ] = 0 end
		while true do
			local inside = true
			for w = 1, n do
				local i = tileAt[ w ] * axis[ w ].tile + offset[ w ] + 1
				if i > axis[ w ].size then inside = false end
				point[ axis[ w ].dim ] = i
			end
			out[ #out + 1 ] = inside and float32( spec:getAt( unpack( point, 1, n ) ) ) or "\0\0\0\0"
			local w = n
			while w > 0 do
				offset[ w ] = offset[ w ] + 1
				if offset[ w ] < axis[ w ].tile then break end
				offset[ w ] = 0
				w = w - 1
			end
			if w == 0 then break end
		end
		assert( f:write( table.concat( out ) ) )
		local w = n
		while w > 0 do
			tileAt[ w ] = tileAt[ w ] + 1
			if tileAt[ w ] < tiles[ w ] then break end
			tileAt[ w ] = 0
			w = w - 1
		end
		if w == 0 then break end
	end
	assert( f:close() )
end

local function permutations( n )
	if n == 1 then return { { 1 } } end
	local out = {}
	for _, p in ipairs( permutations( n - 1 ) ) do
		for at = n, 1, -1 do
			local q = { unpack( p ) }
			table.insert( q, at, n )
			table.insert( out, q )
		end
	end
	return out
end

-- The project may show the axes of a file in another order. Return order and
-- shift (the POCA calibration) for referencing the UCSF file itself, or nil if
-- it cannot be matched.
local function matchUcsf( path, shown )
	local raw = spec.openSpectrum( path )
	if not raw then return nil end
	local n = raw:getDimCount()
	if n ~= shown:getDimCount() then return nil end

	-- order[w] is the shown dimension that holds file axis w.
	for _, order in ipairs( permutations( n ) ) do
		local ok = true
		for w = 1, n do
			local d = order[ w ]
			if raw:getSampleCount( w ) ~= shown:getSampleCount( d ) or
				raw:getIsotope( w ) ~= shown:getIsotope( d ) then ok = false end
		end
		local k = 1
		while ok and k <= 40 do
			local p, q = {}, {}
			for w = 1, n do
				local i = ( k * ( 7 * w + 3 ) * 13 ) % raw:getSampleCount( w ) + 1
				p[ w ] = i
				q[ order[ w ] ] = i
			end
			if raw:getAt( unpack( p, 1, n ) ) ~= shown:getAt( unpack( q, 1, n ) ) then ok = false end
			k = k + 1
		end
		if ok then
			local shift = {}
			for w = 1, n do
				local first = shown:getPpmRange( order[ w ] )
				local plain = raw:getPpmRange( w )
				shift[ w ] = first - plain
			end
			return order, shift
		end
	end
	return nil
end

---------------------------------------------------------------- project

local function chooseProject()
	local projects = cara:getProjects()
	local names = sortedKeys( projects )
	if givenProject then return projects[ givenProject ] end
	if #names == 1 then return projects[ names[ 1 ] ] end
	if #names == 0 then error( "the repository has no project" ) end
	local picked = dlg.getSymbol( "Export to POKY", "Project:", unpack( names ) )
	return picked and projects[ picked ]
end

local function residueName( res )
	local t = res:getType()
	if not t then return nil end
	return t:getShort(), t:getLetter()
end

-- "G12" for the residue that is offset positions from res.
local function groupName( project, res, offset )
	if not res then return nil end
	if offset ~= 0 then
		local nr = res:getNr() + offset
		res = nil
		for _, r in pairs( project:getSequence() ) do
			if r:getNr() == nr then res = r end
		end
		if not res then return nil end
	end
	local _, letter = residueName( res )
	if not letter or letter == "" then return nil end
	return letter .. res:getNr()
end

-- A label reads "?CA-1": state mark (? draft, ! final, none), atom, offset.
local function splitLabel( label )
	local bare = string.gsub( label, "^[%?!]+", "" )
	local tag, off = string.match( bare, "^(.-)([%+%-]%d+)$" )
	if tag then return tag, tonumber( off ) end
	return bare, 0
end

local function unlabelled( label )
	return splitLabel( label ) == ""
end

-- The spins of a system that can stand for a path label on one dimension.
local function candidates( system, label, isotope )
	if unlabelled( label ) then
		-- The spectrum type names no atom here: any spin of the nucleus will do.
		local any = {}
		for _, s in pairs( system:getSpins() ) do
			if s:getIsotope() == isotope then
				local tag, off = splitLabel( s:getLabel() )
				if tag == "" then tag = nil end
				table.insert( any, { spin = s, system = system, tag = tag, off = off } )
			end
		end
		return any
	end
	local tag, off = splitLabel( label )
	local found = {}
	if off == -1 and system:getPred() then
		for _, s in pairs( system:getPred():getSpins() ) do
			if splitLabel( s:getLabel() ) == tag then
				table.insert( found, { spin = s, system = system:getPred(), tag = tag, off = 0 } )
			end
		end
	end
	if #found > 0 then return found end
	for _, s in pairs( system:getSpins() ) do
		local own, ownOff = splitLabel( s:getLabel() )
		if own == tag and ownOff == off then
			table.insert( found, { spin = s, system = system, tag = tag, off = off } )
		end
	end
	return found
end

local function freeSpins( system, isotope )
	local found = {}
	for _, s in pairs( system:getSpins() ) do
		if unlabelled( s:getLabel() ) and s:getIsotope() == isotope then
			table.insert( found, { spin = s, system = system, off = 0 } )
		end
	end
	return found
end

-- The name of one axis of a peak as POKY's reader can take it back, or nil and
-- the text to keep in the note instead.
local function atomName( group, tag )
	local atom = word( tag, "?" )
	-- "-" separates the axes, so neither part may hold one.
	if string.find( group, "-", 1, true ) or string.find( atom, "-", 1, true ) or
		not string.match( atom, "^[HhCcNnQqMm]" ) then
		return nil, group .. atom
	end
	return { group = group, atom = atom }
end

-- "C3HA-Q4HN": one part per axis in file order; an axis of the same residue as
-- the one before omits it.
local function assignment( atoms, order )
	local parts, previous = {}, nil
	for w = 1, #order do
		local a = atoms[ order[ w ] ]
		if a then
			-- A digit before H, C, N, Q or M would be read as a new residue.
			local short = a.group == previous and not string.match( a.atom, "%d.*[HhCcNnQqMm]" )
			parts[ w ] = ( short and "" or a.group ) .. a.atom
		else
			parts[ w ] = "?"
		end
		previous = a and a.group
	end
	return table.concat( parts, "-" )
end

local function inferredPeaks( project, shown )
	local n = shown:getDimCount()
	local peaks, seen = {}, {}
	local kind = shown:getType()
	if kind and kind:isNoesy() then
		note( "  " .. shown:getName() .. ": NOESY, peaks only from peak lists" )
		return peaks
	end
	local function combine( lists )
		local pick = {}
		local function step( d )
			if d > n then
				local ids, used = {}, {}
				for i = 1, n do
					local id = pick[ i ].spin:getId()
					if used[ id ] then return end
					used[ id ] = true
					ids[ i ] = id
				end
				local key = table.concat( ids, " " )
				if seen[ key ] then return end
				seen[ key ] = true
				local pos, atoms, lost = {}, {}, {}
				for i = 1, n do
					local c = pick[ i ]
					pos[ i ] = c.spin:getShift( shown )
					local group = c.tag and groupName( project, c.system:getResidue(), c.off )
					if group then
						local name, text = atomName( group, c.tag )
						atoms[ i ] = name
						if text then table.insert( lost, text ) end
					end
				end
				table.insert( peaks, { atoms = atoms, pos = pos, ids = ids, lost = lost } )
				return
			end
			for _, c in ipairs( lists[ d ] ) do
				pick[ d ] = c
				step( d + 1 )
			end
		end
		step( 1 )
	end

	local systems = project:getSystems()
	for _, id in ipairs( sortedKeys( systems ) ) do
		local system = systems[ id ]
		local res = system:getResidue()
		local before = 0
		for _ in pairs( seen ) do before = before + 1 end
		if kind then
			local mid = res and res:getType()
			local ex
			if mid then
				local pred = system:getPred() and system:getPred():getResidue()
				local lhs = pred and pred:getType()
				if lhs then
					ex = spec.createExperiment( kind, mid, lhs )
				else
					ex = spec.createExperiment( kind, mid )
				end
			else
				ex = spec.createExperiment( kind )
			end
			for p = 1, ex:getCount() do
				local path = ex:getPath( p )
				local lists, complete = {}, true
				for d = 1, n do
					lists[ d ] = candidates( system, path[ d ] or "", shown:getIsotope( d ) )
					if #lists[ d ] == 0 then
						lists[ d ] = freeSpins( system, shown:getIsotope( d ) )
					end
					if #lists[ d ] == 0 then complete = false end
				end
				if complete then combine( lists ) end
			end
		end
		-- A 2D spectrum of two nuclei shows unlabelled pairs even without a path.
		local after = 0
		for _ in pairs( seen ) do after = after + 1 end
		if after == before and n == 2 and shown:getIsotope( 1 ) ~= shown:getIsotope( 2 ) then
			local lists = { freeSpins( system, shown:getIsotope( 1 ) ), freeSpins( system, shown:getIsotope( 2 ) ) }
			if #lists[ 1 ] > 0 and #lists[ 2 ] > 0 then combine( lists ) end
		end
	end
	return peaks
end

local function isotopeKey( object, n )
	local t = {}
	for d = 1, n do t[ d ] = object:getIsotope( d ) end
	return table.concat( t, " " )
end

-- map[d] is the list dimension that holds spectrum dimension d, or nil if the
-- nuclei differ.
local function listMap( list, shown )
	local n = shown:getDimCount()
	if list:getDimCount() ~= n then return nil end
	local map, used = {}, {}
	for d = 1, n do
		if list:getIsotope( d ) == shown:getIsotope( d ) then map[ d ] = d; used[ d ] = true end
	end
	for d = 1, n do
		for l = 1, n do
			if not map[ d ] and not used[ l ] and list:getIsotope( l ) == shown:getIsotope( d ) then
				map[ d ] = l
				used[ l ] = true
			end
		end
		if not map[ d ] then return nil end
	end
	return map
end

-- A peak of a peak list, with its own label and spin assignment.
local function listPeak( project, peak, shown, map )
	local at = { peak:getPos( shown ) }
	local spins = { peak:getAssig() }
	local pos, atoms, ids, lost, unnamed = {}, {}, {}, {}, 0
	for d = 1, #map do
		pos[ d ] = at[ map[ d ] ]
		ids[ d ] = spins[ map[ d ] ] or 0
		if ids[ d ] ~= 0 then
			local s = project:getSpin( ids[ d ] )
			local system = s and s:getSystem()
			local tag, off = "", 0
			if s then tag, off = splitLabel( s:getLabel() ) end
			local label = tag
			local group = system and groupName( project, system:getResidue(), off )
			if group and tag ~= "" then
				local name, text = atomName( group, tag )
				atoms[ d ] = name
				if text then table.insert( lost, text ) end
			else
				-- No residue or no atom name: POKY cannot hold this assignment.
				unnamed = unnamed + 1
				local where = group or ( system and "system " .. system:getId() ) or "no system"
				table.insert( lost, "spin " .. ids[ d ] .. " " .. label .. " (" .. where .. ")" )
			end
		end
	end
	return { atoms = atoms, pos = pos, ids = ids, lost = lost, label = oneLine( peak:getLabel() ),
		unnamed = unnamed }
end

local function samePlace( a, b )
	for d = 1, #a.pos do
		if string.format( "%.3f", a.pos[ d ] ) ~= string.format( "%.3f", b.pos[ d ] ) then return false end
	end
	return true
end

-- Put the list peaks beside the peaks inferred from the spins. A list peak is
-- never dropped, however close it is to another one. An inferred peak gives way
-- to a list peak that has the same spins on every axis, or that lies at the same
-- printed position without contradicting it (then its assignment is taken over).
local function mergePeaks( inferred, listed )
	local used = {}
	local function sameSpins( a, b, partial )
		for d = 1, #a.ids do
			if a.ids[ d ] ~= b.ids[ d ] and not ( partial and a.ids[ d ] == 0 ) then return false end
		end
		return true
	end
	for _, p in ipairs( listed ) do
		for i, q in ipairs( inferred ) do
			if not used[ i ] and sameSpins( p, q ) then used[ i ] = true; p.replaced = true; break end
		end
	end
	for _, p in ipairs( listed ) do
		if not p.replaced then
			local found = {}
			for i, q in ipairs( inferred ) do
				if not used[ i ] and samePlace( p, q ) and sameSpins( p, q, true ) then
					table.insert( found, i )
				end
			end
			if #found == 1 then
				local q = inferred[ found[ 1 ] ]
				used[ found[ 1 ] ] = true
				for d = 1, #p.ids do
					if p.ids[ d ] == 0 then p.atoms[ d ] = q.atoms[ d ] end
				end
				for _, text in ipairs( q.lost ) do table.insert( p.lost, text ) end
			end
		end
	end
	local out = {}
	for i, q in ipairs( inferred ) do
		if not used[ i ] then table.insert( out, q ) end
	end
	for _, p in ipairs( listed ) do table.insert( out, p ) end
	return out
end

local function peakNote( p )
	local parts = {}
	if p.label and p.label ~= "" then table.insert( parts, p.label ) end
	if p.lost and #p.lost > 0 then
		table.insert( parts, "[POCA: " .. oneLine( table.concat( p.lost, ", " ) ) .. "]" )
	end
	return table.concat( parts, " " )
end

local function matches( list, spectra )
	local found = {}
	for _, id in ipairs( sortedKeys( spectra ) ) do
		if listMap( list, spectra[ id ] ) then table.insert( found, id ) end
	end
	return found
end

-- The spectrum each peak list belongs to, and why a list has none.
local function assignLists( lists, spectra )
	local at, why = {}, {}
	for _, lid in ipairs( sortedKeys( lists ) ) do
		local list = lists[ lid ]
		local home = list:getHome()
		if spectra[ home ] then
			if listMap( list, spectra[ home ] ) then
				at[ lid ] = home
			else
				why[ lid ] = "its nuclei differ from those of its home spectrum " .. spectra[ home ]:getName()
			end
		else
			local found = matches( list, spectra )
			if #found == 1 then
				at[ lid ] = found[ 1 ]
				note( "peak list " .. list:getName() .. " has no home spectrum; only " ..
					spectra[ found[ 1 ] ]:getName() .. " has its nuclei" )
			else
				why[ lid ] = "it has no home spectrum and " .. #found .. " spectra have its nuclei" ..
					( #found > 0 and " (set one with \"Set Peaklist Owner\" in MonoScope)" or "" )
			end
		end
	end
	return at, why
end

---------------------------------------------------------------- export

-- At most 18 lines, so that the message fits a 1366x768 screen. What was left
-- out or changed comes first.
local function summary( dir )
	if #notes <= 18 then return table.concat( notes, "\n" ) end
	local first, rest = {}, {}
	for i = 1, #notes - 1 do
		local text = notes[ i ]
		local warning = string.find( text, "NOT exported", 1, true ) or string.find( text, "skipped", 1, true )
		table.insert( warning and first or rest, text )
	end
	local shown = {}
	for _, list in ipairs( { first, rest } ) do
		for _, text in ipairs( list ) do
			if #shown < 16 then table.insert( shown, text ) end
		end
	end
	table.insert( shown, ( #notes - 1 - #shown ) .. " more lines, " .. #first ..
		" warnings in all: see " .. dir .. "/export-report.txt" )
	table.insert( shown, notes[ #notes ] )
	return table.concat( shown, "\n" )
end

local function export()
	local project = chooseProject()
	if not project then return end
	local dir = givenDir
	if not dir then
		dir = dlg.getSaveFileName( "Export to POKY: folder to create" )
		if not dir then return end
	end
	dir = string.gsub( dir, "[/\\]+$", "" )
	if exists( dir .. "/return.tsv" ) then
		error( dir .. " already holds an export; choose another name" )
	end

	local residues = {}
	local sequence = project:getSequence()
	for _, id in ipairs( sortedKeys( sequence ) ) do
		table.insert( residues, sequence[ id ] )
	end
	table.sort( residues, function( a, b ) return a:getNr() < b:getNr() end )
	for i = 2, #residues do
		if residues[ i ]:getNr() == residues[ i - 1 ]:getNr() then
			error( "residue number " .. residues[ i ]:getNr() ..
				" occurs twice; POKY needs one chain per export" )
		end
	end

	makeDir( dir .. "/peaks" )
	makeDir( dir .. "/Spectra" )
	local molecule, condition = word( project:getName(), "MOL" ), "cond1"
	local index = { "format\tpoky-poca-return\t1" }

	local lines = {}
	for _, r in ipairs( residues ) do
		local short = residueName( r )
		if not short or short == "" then
			note( "residue " .. r:getNr() .. " has no type; written as UNK" )
			short = "UNK"
		end
		table.insert( lines, string.format( "%s %5d", short, r:getNr() ) )
	end
	if #lines > 0 then
		writeFile( dir .. "/sequence.seq", table.concat( lines, "\n" ) .. "\n" )
		table.insert( index, "sequence\t" .. molecule .. "\tsequence.seq" )
	else
		note( "the project has no sequence" )
	end

	local spectra = project:getSpectra()
	local lists = project:getPeakLists()
	local listAt, listWhy = assignLists( lists, spectra )
	local listDone, names, written = {}, {}, 0
	for _, id in ipairs( sortedKeys( spectra ) ) do
		local shown = spectra[ id ]
		local base = word( shown:getName(), "spectrum" .. id )
		base = string.gsub( base, "%.[A-Za-z0-9]+$", "" )
		if base == "" then base = "spectrum" .. id end
		local name, k = base, 2
		-- The file system may ignore case where string.lower does not.
		while names[ string.lower( name ) ] or exists( dir .. "/peaks/" .. name .. ".list" ) do
			name = base .. "-" .. k
			k = k + 1
		end
		names[ string.lower( name ) ] = true

		local ok, err = pcall( function()
			local n = shown:getDimCount()
			if n < 2 then error( "1D spectra are not exported" ) end
			local source = shown:getFilePath()
			local ucsf, order, shift = nil, nil, nil
			if string.match( string.lower( source ), "%.ucsf$" ) then
				order, shift = matchUcsf( source, shown )
				if order then
					ucsf = "Spectra/" .. name .. ".ucsf"
					print( "copying " .. ucsf )
					copyFile( source, dir .. "/" .. ucsf )
				end
			end
			if not ucsf then
				-- Keep the direct dimension, which POCA shows first, as the fastest axis.
				order, shift = {}, {}
				for w = 1, n do order[ w ] = n - w + 1; shift[ w ] = 0 end
				-- A proton dimension goes last, as in a Sparky file.
				if shown:getIsotope( order[ n ] ) ~= "H1" then
					for w = n - 1, 1, -1 do
						if shown:getIsotope( order[ w ] ) == "H1" then
							table.insert( order, table.remove( order, w ) )
							break
						end
					end
				end
				ucsf = "Spectra/" .. name .. ".ucsf"
				print( "writing " .. ucsf )
				writeUcsf( dir .. "/" .. ucsf, shown, order )
			end

			local listed, mine, unnamed = {}, {}, 0
			for _, lid in ipairs( sortedKeys( lists ) ) do
				if listAt[ lid ] == id then
					local list = lists[ lid ]
					local map = listMap( list, shown )
					local all = list:getPeaks()
					local count, guesses = 0, 0
					for _, pid in ipairs( sortedKeys( all ) ) do
						local p = listPeak( project, all[ pid ], shown, map )
						table.insert( listed, p )
						count = count + 1
						unnamed = unnamed + p.unnamed
						for _ in pairs( all[ pid ]:getGuesses() ) do guesses = guesses + 1 end
					end
					table.insert( mine, { id = lid, name = list:getName(), count = count, guesses = guesses } )
				end
			end
			local peaks = mergePeaks( inferredPeaks( project, shown ), listed )

			local out = { "      Assignment" }
			for w = 1, n do out[ 1 ] = out[ 1 ] .. string.format( " %10s", "w" .. w ) end
			table.insert( out, "" )
			for _, p in ipairs( peaks ) do
				local line = string.format( "%17s ", assignment( p.atoms, order ) )
				for w = 1, n do line = line .. string.format( "%10.3f ", p.pos[ order[ w ] ] ) end
				local text = peakNote( p )
				if text ~= "" then line = line .. " " .. text end
				table.insert( out, line )
			end
			writeFile( dir .. "/peaks/" .. name .. ".list", table.concat( out, "\n" ) .. "\n" )

			local row = { "spectrum", name, "peaks/" .. name .. ".list", molecule, condition, ucsf }
			local shifted = false
			for w = 1, n do if math.abs( shift[ w ] ) > 0.00005 then shifted = true end end
			if shifted then
				local s = {}
				for w = 1, n do s[ w ] = string.format( "%.6f", shift[ w ] ) end
				table.insert( row, table.concat( s, "," ) )
			end
			table.insert( index, table.concat( row, "\t" ) )
			written = written + 1
			note( name .. ": " .. #peaks .. " peaks" )
			for _, l in ipairs( mine ) do
				listDone[ l.id ] = true
				note( "  peak list " .. l.name .. ": " .. l.count .. " peaks in peaks/" .. name .. ".list" )
				if l.guesses > 0 then
					note( "  peak list " .. l.name .. ": " .. l.guesses .. " assignment guesses not exported" )
				end
			end
			if unnamed > 0 then
				note( "  " .. unnamed .. " assigned peak axes have no residue or atom name; see the peak notes" )
			end
			local renamed = 0
			for _, p in ipairs( peaks ) do
				if p.lost and #p.lost > 0 then renamed = renamed + 1 end
			end
			if renamed > 0 then
				note( "  " .. renamed .. " peaks keep an assignment in their note only" )
			end
		end )
		if not ok then
			note( "skipped " .. shown:getName() .. ": " .. tostring( err ) )
			for lid, sid in pairs( listAt ) do
				if sid == id then listWhy[ lid ] = "its spectrum " .. shown:getName() .. " was skipped" end
			end
		end
	end
	for _, lid in ipairs( sortedKeys( lists ) ) do
		if not listDone[ lid ] then
			note( "peak list " .. lists[ lid ]:getName() .. " NOT exported: " ..
				( listWhy[ lid ] or "its spectrum was not written" ) )
		end
	end
	-- The full report goes into the folder; a message box does not scroll.
	local function finish()
		writeFile( dir .. "/export-report.txt", table.concat( notes, "\n" ) .. "\n" )
		if not givenDir then
			local text = summary( dir )
			if written > 0 then
				text = text .. "\n\nTo open it in POKY: File > Import, under Project (iz), then choose\n" .. dir .. "/return.tsv"
			end
			dlg.showInfo( "Export to POKY", text )
		end
	end
	if written == 0 then
		-- Without a spectrum POKY cannot open the folder, so it gets no return.tsv.
		note( "no spectrum was exported; " .. dir .. " is not a POKY package" )
		finish()
		return
	end

	-- One row per atom: POKY keeps one shift, the last it reads.
	local atomRows, atomKeys = {}, {}
	local systems = project:getSystems()
	for _, sid in ipairs( sortedKeys( systems ) ) do
		local system = systems[ sid ]
		local spins = system:getSpins()
		for _, spinId in ipairs( sortedKeys( spins ) ) do
			local s = spins[ spinId ]
			local label = s:getLabel()
			if not unlabelled( label ) then
				local tag, off = splitLabel( label )
				local group = groupName( project, system:getResidue(), off )
				if group then
					local atom, nuc = word( tag, "?" ), nucleus( s:getIsotope() )
					local key = group .. " " .. atom .. " " .. nuc
					if not atomRows[ key ] then
						atomRows[ key ] = {}
						table.insert( atomKeys, key )
					end
					table.insert( atomRows[ key ], { group = group, atom = atom, nuc = nuc,
						shift = s:getShift(), own = off == 0 } )
				end
			end
		end
	end
	local rows, count = { "  Group  Atom Nuc  Shift   SDev    #", "" }, 0
	for _, key in ipairs( atomKeys ) do
		local same = atomRows[ key ]
		local kept = same[ 1 ]
		for _, r in ipairs( same ) do
			if r.own then kept = r; break end
		end
		local others = {}
		for _, r in ipairs( same ) do
			local value = string.format( "%.3f", r.shift )
			if value ~= string.format( "%.3f", kept.shift ) then table.insert( others, value ) end
		end
		if #others > 0 then
			note( kept.group .. " " .. kept.atom .. ": resonance list has " .. string.format( "%.3f", kept.shift ) ..
				", not " .. table.concat( others, ", " ) .. " of another spin" )
		end
		table.insert( rows, string.format( "%7s %5s %3s %7.3f %6.3f %3d",
			kept.group, kept.atom, kept.nuc, kept.shift, 0, 0 ) )
		count = count + 1
	end
	if count > 0 then
		writeFile( dir .. "/resonances.list", table.concat( rows, "\n" ) .. "\n" )
		table.insert( index, "resonances\t" .. molecule .. "\t" .. condition .. "\tresonances.list" )
	end

	-- Written last: it marks the export as complete.
	writeFile( dir .. "/return.tsv", table.concat( index, "\n" ) .. "\n" )
	note( "exported " .. written .. " spectra and " .. count .. " resonances to " .. dir )
	finish()
end

export()
