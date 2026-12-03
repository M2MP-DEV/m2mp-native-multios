-- SPDX-License-Identifier: MIT
-- Stack Control: a small macOS app that starts, stops and watches one stack of stackctl.
-- It only draws the window; stack-control.sh in the app's Resources runs stackctl, and the services and their
-- state come from `stackctl status --json`. Built with build_app.sh (osacompile, no Xcode project).

use AppleScript version "2.7"
use framework "AppKit"
use framework "Foundation"
use scripting additions

property panelWidth : 560
property buttonWidth : 274
property buttonHeight : 32
property gap : 12
property defaultsKey : "StackFile"

-- the text of output bytes: UTF-8, else Latin-1 (every byte is a character there), so odd bytes never stop the app
on textOfData(outputData)
	if outputData is missing value then return ""
	set outputString to current application's NSString's alloc()'s initWithData:outputData encoding:(current application's NSUTF8StringEncoding)
	if outputString is missing value then set outputString to current application's NSString's alloc()'s initWithData:outputData encoding:(current application's NSISOLatin1StringEncoding)
	if outputString is missing value then return ""
	return outputString as text
end textOfData

-- runs stack-control.sh with the given arguments; returns {exit status, standard output, standard error}. Standard
-- error goes to a temporary file, not a second pipe: a helper that writes much to both cannot block on a full pipe.
on runHelper(helperPath, argumentList)
	set fileManager to current application's NSFileManager's defaultManager()
	set errorPath to (current application's NSTemporaryDirectory()'s stringByAppendingPathComponent:("stack-control-" & ((current application's NSUUID's UUID()'s UUIDString()) as text) & ".err"))
	fileManager's createFileAtPath:errorPath |contents|:(missing value) attributes:(missing value)
	set errorHandle to current application's NSFileHandle's fileHandleForWritingAtPath:errorPath
	set task to current application's NSTask's alloc()'s init()
	task's setExecutableURL:(current application's NSURL's fileURLWithPath:"/bin/sh")
	task's setArguments:({helperPath} & argumentList)
	set outputPipe to current application's NSPipe's pipe()
	task's setStandardOutput:outputPipe
	if errorHandle is not missing value then task's setStandardError:errorHandle
	if (task's launchAndReturnError:(missing value)) is false then
		fileManager's removeItemAtPath:errorPath |error|:(missing value)
		return {1, "", "stack-control.sh could not be started."}
	end if
	set outputData to outputPipe's fileHandleForReading()'s readDataToEndOfFile()
	task's waitUntilExit()
	if errorHandle is not missing value then errorHandle's closeFile()
	set errorText to my textOfData(current application's NSData's dataWithContentsOfFile:errorPath)
	fileManager's removeItemAtPath:errorPath |error|:(missing value)
	return {(task's terminationStatus()) as integer, my textOfData(outputData), errorText}
end runHelper

-- what a helper run said, for a message: standard error first, then standard output
on helperMessage(helperResult)
	set errorText to item 3 of helperResult
	set outputText to item 2 of helperResult
	if errorText is "" then return outputText
	if outputText is "" then return errorText
	return errorText & return & outputText
end helperMessage

-- a string value of a JSON object, "" when the key is missing, null or not a string
on jsonText(jsonObject, keyName)
	set value to jsonObject's objectForKey:keyName
	if value is missing value then return ""
	if not ((value's isKindOfClass:(current application's NSString)) as boolean) then return ""
	return value as text
end jsonText

-- the services of the stack: {true, stack name, {{name, state, log}, ...}} or {false, "", {}, message}. Only standard
-- output is read as JSON; a warning on standard error does not spoil the status.
on readStatus(helperPath, stackFile)
	set helperResult to my runHelper(helperPath, {stackFile, "status"})
	if (item 1 of helperResult) is not 0 and (item 1 of helperResult) is not 3 then return {false, "", {}, my helperMessage(helperResult)}
	set jsonData to (current application's NSString's stringWithString:(item 2 of helperResult))'s dataUsingEncoding:(current application's NSUTF8StringEncoding)
	set doc to missing value
	if jsonData is not missing value then set doc to current application's NSJSONSerialization's JSONObjectWithData:jsonData options:0 |error|:(missing value)
	if doc is missing value then return {false, "", {}, "stackctl did not answer with a status: " & my helperMessage(helperResult)}
	if not ((doc's isKindOfClass:(current application's NSDictionary)) as boolean) then return {false, "", {}, "stackctl answered with an unexpected status."}
	set serviceArray to doc's objectForKey:"services"
	if serviceArray is missing value then return {false, "", {}, "stackctl answered without services."}
	if not ((serviceArray's isKindOfClass:(current application's NSArray)) as boolean) then return {false, "", {}, "stackctl answered without services."}
	set rows to {}
	repeat with i from 0 to ((serviceArray's |count|()) - 1)
		set serviceItem to (serviceArray's objectAtIndex:i)
		if ((serviceItem's isKindOfClass:(current application's NSDictionary)) as boolean) then
			set serviceName to my jsonText(serviceItem, "name")
			if serviceName is not "" then set end of rows to {serviceName, my jsonText(serviceItem, "state"), my jsonText(serviceItem, "log")}
		end if
	end repeat
	return {true, my jsonText(doc, "stack"), rows, ""}
end readStatus

on chooseStackFile()
	set openPanel to current application's NSOpenPanel's openPanel()
	openPanel's setMessage:"Choose the stack file (stack.toml) of the stack to control."
	openPanel's setCanChooseDirectories:false
	openPanel's setAllowsMultipleSelection:false
	openPanel's setAllowedFileTypes:{"toml"}
	if ((openPanel's runModal()) as integer) is 1 then return (openPanel's |URL|()'s |path|()) as text
	return missing value
end chooseStackFile

on showMessage(titleText, detailText)
	set messageDialog to current application's NSAlert's alloc()'s init()
	messageDialog's setMessageText:titleText
	if (length of detailText) > 2000 then set detailText to "..." & (text -2000 thru -1 of detailText)
	messageDialog's setInformativeText:detailText
	messageDialog's addButtonWithTitle:"OK"
	messageDialog's runModal()
end showMessage

on confirmAction(questionText)
	set confirmDialog to current application's NSAlert's alloc()'s init()
	confirmDialog's setMessageText:questionText
	confirmDialog's setInformativeText:"Programs connected to these services lose their connection."
	confirmDialog's addButtonWithTitle:"Continue"
	confirmDialog's addButtonWithTitle:"Cancel"
	return ((confirmDialog's runModal()) as integer) = 1000
end confirmAction

-- button of the panel: ends the modal session and reports its tag as the result of runModal
on panelButtonClicked:sender
	current application's NSApp's stopModalWithCode:(sender's tag())
end panelButtonClicked:

on addLabel(panelView, labelText, topY, panelHeight)
	set labelField to current application's NSTextField's labelWithString:labelText
	labelField's setFont:(current application's NSFont's boldSystemFontOfSize:12)
	labelField's setTextColor:(current application's NSColor's secondaryLabelColor())
	labelField's setFrame:{{0, panelHeight - topY - 18}, {panelWidth, 18}}
	panelView's addSubview:labelField
end addLabel

on addText(panelView, textValue, leftX, topY, fieldWidth, panelHeight, textColor)
	set textField to current application's NSTextField's labelWithString:textValue
	textField's setFont:(current application's NSFont's systemFontOfSize:13)
	if textColor is not missing value then textField's setTextColor:textColor
	textField's setFrame:{{leftX, panelHeight - topY - 18}, {fieldWidth, 18}}
	panelView's addSubview:textField
end addText

on addButton(panelView, titleText, tagValue, columnIndex, topY, panelHeight)
	set panelButton to current application's NSButton's buttonWithTitle:titleText target:me action:"panelButtonClicked:"
	panelButton's setTag:tagValue
	panelButton's setControlSize:(current application's NSControlSizeLarge)
	panelButton's setFrame:{{columnIndex * (buttonWidth + gap), panelHeight - topY - buttonHeight}, {buttonWidth, buttonHeight}}
	panelView's addSubview:panelButton
end addButton

on addSmallButton(panelView, titleText, tagValue, leftX, topY, panelHeight, fieldWidth)
	set panelButton to current application's NSButton's buttonWithTitle:titleText target:me action:"panelButtonClicked:"
	panelButton's setTag:tagValue
	panelButton's setControlSize:(current application's NSControlSizeSmall)
	panelButton's setFont:(current application's NSFont's systemFontOfSize:11)
	panelButton's setFrame:{{leftX, panelHeight - topY - 22}, {fieldWidth, 22}}
	panelView's addSubview:panelButton
end addSmallButton

-- one row of the services table: name, coloured state, start or stop, restart, log
on addServiceRow(panelView, serviceRow, rowIndex, topY, panelHeight)
	set stateText to item 2 of serviceRow
	if stateText is "running" then
		set dotColor to current application's NSColor's systemGreenColor()
	else
		set dotColor to current application's NSColor's systemGrayColor()
	end if
	my addText(panelView, item 1 of serviceRow, 0, topY + 2, 190, panelHeight, missing value)
	my addText(panelView, "●", 190, topY + 2, 16, panelHeight, dotColor)
	my addText(panelView, stateText, 208, topY + 2, 100, panelHeight, missing value)
	set baseTag to 100 + rowIndex * 10
	if stateText is "running" then
		my addSmallButton(panelView, "Stop", baseTag + 2, 312, topY, panelHeight, 76)
	else
		my addSmallButton(panelView, "Start", baseTag + 1, 312, topY, panelHeight, 76)
	end if
	my addSmallButton(panelView, "Restart", baseTag + 3, 392, topY, panelHeight, 84)
	my addSmallButton(panelView, "Log", baseTag + 4, 480, topY, panelHeight, 80)
end addServiceRow

on runAction(helperPath, stackFile, argumentList, titleText)
	set helperResult to my runHelper(helperPath, {stackFile} & argumentList)
	if (item 1 of helperResult) is not 0 then my showMessage(titleText, my helperMessage(helperResult))
end runAction

on run
	current application's NSApp's activateIgnoringOtherApps:true
	set bundlePath to (current application's NSBundle's mainBundle()'s bundlePath()) as text
	set helperPath to bundlePath & "/Contents/Resources/stack-control.sh"
	set userDefaults to current application's NSUserDefaults's standardUserDefaults()
	set storedFile to userDefaults's stringForKey:defaultsKey
	set stackFile to missing value
	if storedFile is not missing value then set stackFile to storedFile as text
	repeat
		set serviceRows to {}
		set stackName to ""
		if stackFile is missing value then
			set statusText to "No stack file chosen yet."
		else if not ((current application's NSFileManager's defaultManager()'s fileExistsAtPath:stackFile) as boolean) then
			set statusText to "The stack file is gone: " & stackFile
		else
			set statusResult to my readStatus(helperPath, stackFile)
			if item 1 of statusResult then
				set stackName to item 2 of statusResult
				set serviceRows to item 3 of statusResult
				set runningCount to 0
				repeat with serviceRow in serviceRows
					if (item 2 of serviceRow) is "running" then set runningCount to runningCount + 1
				end repeat
				set statusText to "Stack " & stackName & ": " & runningCount & " of " & (count of serviceRows) & " services running." & return & stackFile
			else
				set statusText to "The status could not be read." & return & (item 4 of statusResult)
			end if
		end if
		set rowCount to count of serviceRows
		set shiftY to 0
		if rowCount > 0 then set shiftY to 24 + rowCount * 30 + 22
		set panelHeight to 124 + shiftY
		set panelView to current application's NSView's alloc()'s initWithFrame:{{0, 0}, {panelWidth, panelHeight}}
		if rowCount > 0 then
			my addLabel(panelView, "SERVICES", 0, panelHeight)
			set rowTop to 24
			repeat with i from 1 to rowCount
				my addServiceRow(panelView, item i of serviceRows, i, rowTop, panelHeight)
				set rowTop to rowTop + 30
			end repeat
		end if
		my addLabel(panelView, "STACK", shiftY, panelHeight)
		if rowCount > 0 then
			my addButton(panelView, "Start all", 1, 0, shiftY + 24, panelHeight)
			my addButton(panelView, "Stop all", 2, 1, shiftY + 24, panelHeight)
			my addButton(panelView, "Restart all", 3, 0, shiftY + 64, panelHeight)
			my addButton(panelView, "Choose stack file…", 4, 1, shiftY + 64, panelHeight)
		else
			my addButton(panelView, "Choose stack file…", 4, 0, shiftY + 24, panelHeight)
		end if
		set statusDialog to current application's NSAlert's alloc()'s init()
		statusDialog's setMessageText:"Stack Control"
		statusDialog's setInformativeText:statusText
		statusDialog's setAccessoryView:panelView
		statusDialog's addButtonWithTitle:"Close"
		statusDialog's addButtonWithTitle:"Refresh"
		statusDialog's layout()
		-- normal window level: the window must not stay above other programs
		statusDialog's |window|()'s setLevel:(current application's NSNormalWindowLevel)
		set choice to (statusDialog's runModal()) as integer
		statusDialog's |window|()'s orderOut:(missing value)
		-- let the window disappear before the next (blocking) call of stackctl
		current application's NSRunLoop's currentRunLoop()'s runUntilDate:(current application's NSDate's dateWithTimeIntervalSinceNow:0.05)
		if choice is 1000 then exit repeat
		if choice > 100 then
			set serviceRow to item ((choice - 100) div 10) of serviceRows
			set actionIndex to choice mod 10
			if actionIndex is 4 then
				set logPath to item 3 of serviceRow
				if ((current application's NSFileManager's defaultManager()'s fileExistsAtPath:logPath) as boolean) then
					try
						do shell script "open -a Console " & quoted form of logPath & " || open -t " & quoted form of logPath
					on error errorText
						my showMessage("Could not open the log", errorText)
					end try
				else
					my showMessage("No log yet", "The service " & (item 1 of serviceRow) & " has not written a log yet.")
				end if
			else
				set actionName to item actionIndex of {"start", "stop", "restart"}
				my runAction(helperPath, stackFile, {actionName, item 1 of serviceRow}, "Could not " & actionName & " " & (item 1 of serviceRow))
			end if
		else if choice is 1 then
			my runAction(helperPath, stackFile, {"start"}, "Could not start the stack")
		else if choice is 2 then
			if my confirmAction("Stop every service of the stack " & stackName & "?") then my runAction(helperPath, stackFile, {"stop"}, "Could not stop the stack")
		else if choice is 3 then
			if my confirmAction("Restart every service of the stack " & stackName & "?") then my runAction(helperPath, stackFile, {"restart"}, "Could not restart the stack")
		else if choice is 4 then
			set chosenFile to my chooseStackFile()
			if chosenFile is not missing value then
				set stackFile to chosenFile
				userDefaults's setObject:stackFile forKey:defaultsKey
			end if
		end if
	end repeat
	quit
end run
