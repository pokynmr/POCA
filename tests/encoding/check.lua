-- POCA Copyright (c) 2026, The Regents of The University of Colorado
-- This file is ISO-8859-1, like every CARA text file. Written by roundtrip.sh.
local out = assert( io.open( os.getenv( "RESULT" ), "w" ) )
local function check( cond, what )
	out:write( cond and "ok   " or "FAIL ", what, "\n" )
	out:flush()
end
local e, a = "\195\169", "\206\177" -- UTF-8 bytes of e-acute and alpha
check( "é" == e, "Latin-1 script source arrives as UTF-8" )
local pro = cara:getProject( "D" .. e .. "mo" )
check( pro ~= nil, "project found by accented name" )
if pro then
	check( pro:getName() == "Démo", "project name" )
	pro:setAttr( "Note", "Bérénice " .. a )
	check( pro:getAttr( "Note" ) == "Bérénice " .. a, "attribute set and read" )
end
-- ISO-8859-1 bytes, as a script gets them from io.open on an old file (B5)
if pro ~= nil then
	local latin = os.getenv( "RESULT" ) .. ".latin1"
	local f = assert( io.open( latin, "wb" ) )
	f:write( "one \233 two\n" )
	f:close()
	local line = io.open( latin, "rb" ):read( "*l" )
	pro:setAttr( "FromFile", line )
	check( pro:getAttr( "FromFile" ) == "one " .. e .. " two", "ISO-8859-1 bytes from a file become UTF-8" )
	pro:setAttr( "Lines", line .. "\n" .. line )
	pro:setAttr( "Single", "\233" )
	check( pro:getAttr( "Single" ) == e, "a single ISO-8859-1 byte" )
	check( cara:getProject( "D\233mo" ) ~= nil, "project found by a name in ISO-8859-1 bytes" )
end
cara:save( os.getenv( "SAVED" ) )
out:close()
os.exit( 0 )
