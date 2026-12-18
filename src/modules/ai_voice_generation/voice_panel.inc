// Included by generation_panel.cpp only when the voice module is enabled.
namespace script=eleven::script;

void Panel::setupVoice(){
#ifdef _WIN32
    auto create=[&](int id,LPCWSTR type,DWORD style){
        auto h=CreateWindowExW(0,type,L"",WS_CHILD|style,0,0,0,0,window,
                               HMENU(INT_PTR(id)),nullptr,nullptr);
        SendMessage(h,WM_SETFONT,SendMessage(window,WM_GETFONT,0,0),FALSE);
    };
    for(int id:{ModeTitle,VersionsTitle,Summary})create(id,L"STATIC",SS_NOPREFIX|SS_LEFTNOWORDWRAP);
    for(int id:{Grouping,Versions})create(id,L"COMBOBOX",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL);
    for(int id:{Roles,ImportScript,Tags})create(id,L"BUTTON",WS_TABSTOP|BS_PUSHBUTTON);
    SetWindowSubclass(item(Input),childProc,1,DWORD_PTR(this));
    SendMessage(item(Input),EM_SETLIMITTEXT,script::maxScriptBytes*2,0);
#else
    SWELL_MakeSetCurParms(2,2,0,0,window,false,false);
    for(int id:{ModeTitle,VersionsTitle,Summary})SWELL_MakeLabel(-1,"",id,0,0,40,12,0);
    for(int id:{Grouping,Versions})SWELL_MakeCombo(id,0,0,60,14,CBS_DROPDOWNLIST);
    for(int id:{Roles,ImportScript,Tags})SWELL_MakeButton(0,"",id,0,0,36,16,0);
#endif
    label(ModeTitle,"Mode");label(VersionsTitle,"Versions");
    label(Roles,"Roles");label(ImportScript,"Import");label(Tags,"Tags");
    for(auto name:script::names)add(item(Model),name);
    for(auto name:script::modes)add(item(Grouping),name);
    for(int i=1;i<=5;++i)add(item(Versions),std::to_string(i));
    int mode=0,count=1;
    cast.clear();
    if(auto read=api<const char*(*)(const char*,const char*)>("GetExtState")){
        if(auto data=read("Requiem","AIVoiceScript"))std::istringstream(data)>>mode>>count;
        if(auto data=read("Requiem","AIVoiceCast"))cast=script::loadCast(data);
    }
    select(Grouping,std::clamp(mode,0,2));
    select(Versions,std::clamp(count,1,5)-1);
}

void Panel::saveVoice(){
    if(auto save=api<void(*)(const char*,const char*,const char*,bool)>("SetExtState")){
        auto settings=std::to_string(selection(Grouping))+" "+std::to_string(selection(Versions)+1);
        save("Requiem","AIVoiceScript",settings.c_str(),true);
        save("Requiem","AIVoiceCast",script::saveCast(cast).c_str(),true);
    }
}

std::string Panel::voiceText()const{
#ifdef _WIN32
    auto input=item(Input);
    std::vector<wchar_t> data(size_t(GetWindowTextLengthW(input))+1);
    GetWindowTextW(input,data.data(),int(data.size()));
    return silence::utf8(data.data());
#else
    std::vector<char> data(script::maxScriptBytes+2);
    GetWindowText(item(Input),data.data(),int(data.size()));
    return data.data();
#endif
}

void Panel::replaceScript(const std::string& original){
    auto input=item(Input);
#ifdef _WIN32
    auto text=audition::decode(original.c_str());
    std::wstring lines;
    for(auto c:text){
        if(c==L'\n' && (lines.empty() || lines.back()!=L'\r'))lines+=L'\r';
        lines+=c;
    }
    SendMessage(input,EM_SETSEL,0,-1);
    SendMessageW(input,EM_REPLACESEL,TRUE,LPARAM(lines.c_str()));
#else
    setText(input,original);
#endif
    SendMessage(input,EM_SETSEL,0,0);
#ifdef _WIN32
    SendMessage(input,EM_SCROLLCARET,0,0);
#endif
    SetFocus(input);
    updateScript();
}

void Panel::updateScript(){
    auto raw=voiceText();
    script::Plan plan;
    if(raw.size()<=script::maxScriptBytes)plan=script::parse(raw,script::Mode(selection(Grouping)));
    std::string info;
    int versions=selection(Versions)+1;
    auto model=selection(Model);
    bool previous=showSpeed;
    showSpeed=model<2 && !plan.dialogue;
    if(previous!=showSpeed && expanded)layout();
    requestCount=0;
    updatePercent();
    if(raw.size()>script::maxScriptBytes)info="Script exceeds 1 MB.";
    else if(raw.empty())info="Enter dialogue as Role: line, or import a script or selected regions.";
    else if(!plan.error.empty())info=plan.error;
    else{
        requestCount=int(plan.cues.size())*versions;
        info=std::to_string(plan.cues.size())+(plan.cues.size()==1?" cue":" cues");
        if(!plan.roles.empty())info+="   ·   "+std::to_string(plan.roles.size())+(plan.roles.size()==1?" role":" roles");
        info+="   ·   "+std::to_string(requestCount)+(requestCount==1?" request":" requests");
        if(plan.timed)info+="   ·   Timed";
        if(model<2 && (plan.dialogue || plan.tagged))info+="   ·   Choose Eleven v3 or v4";
        else if(plan.dialogue)info+="   ·   Dialogue";
        else if(plan.tagged)info+="   ·   Audio tags";
    }
    label(Summary,info);
    if(job==Job::idle && !voices.empty())labelGenerate();
}

void Panel::updateVoiceButtons(){
    if(destination>=3){
        auto clip=script::identify(audio.file);
        if(clip.batch.empty() || ((destination==5 || destination==7) && clip.start<0))destination=0;
    }
    for(int id:{Roles,ImportScript,Tags,Grouping,Versions,Model,Range})
        EnableWindow(item(id),job==Job::idle || job==Job::list);
}

void Panel::voiceAction(int id,bool context){
    if(!window)return;
    menuOpen=true;
    if(id==ImportScript){
        int choice=popup(window,item(id),{"TXT, CSV or SRT…","Selected REAPER regions"},-1);
        if(window && choice>=0){
            auto source=choice==0?dialogue::loadFile(window):dialogue::selectedRegions();
            if(window && !source.error.empty())status(source.error);
            else if(window && !source.text.empty()){
                select(Grouping,script::lines);
                replaceScript(source.text);
                status("");
            }
        }
    }else if(id==Roles){
        auto plan=script::parse(voiceText(),script::lines);
        if(plan.roles.empty())status("Start each role's line with a name, e.g. Anna: Hello.");
        else if(voices.empty())status("Load voices first.");
        else if(dialogue::castMenu(window,item(id),plan.roles,voices,cast) && window){
            status("");
            updateScript();
        }
    }else{
        int command=dialogue::tagMenu(window,context?nullptr:item(Tags));
        if(window && command==100)start(Job::tagging);
        else if(window && command>0 && command<=int(std::size(script::tags))){
            auto tag="["+std::string(script::tags[command-1])+"] ";
            auto input=item(Input);
            SetFocus(input);
            DWORD start{},end{};
            SendMessage(input,EM_GETSEL,WPARAM(&start),LPARAM(&end));
#ifdef _WIN32
            // A line selection often begins on the timecode or the speaker.
            // Move past that prefix without replacing any selection.
            auto text=audition::decode(voiceText().c_str());
            size_t pos=std::min(size_t(start),text.size());
            size_t begin=pos?text.rfind(L'\n',pos-1)+1:0;
            auto line=silence::utf8(text.substr(begin,text.find(L'\n',begin)-begin).c_str());
            auto prefix=line.substr(0,script::dialogueOffset(line));
            start=DWORD(std::max(pos,begin+audition::decode(prefix.c_str()).size()));
#endif
            SendMessage(input,EM_SETSEL,start,start);
#ifdef _WIN32
            SendMessageW(input,EM_REPLACESEL,TRUE,LPARAM(audition::decode(tag.c_str()).c_str()));
#else
            SendMessage(input,EM_REPLACESEL,TRUE,LPARAM(tag.c_str()));
#endif
            if(selection(Model)<2)select(Model,2);
            updateScript();
        }
#ifdef _WIN32
        else if(window && command==101)SendMessage(item(Input),EM_SETSEL,0,-1);
        else if(window && command)SendMessage(item(Input),command,0,0);
#endif
    }
    menuOpen=false;
}

void Panel::startTags(){
    auto raw=voiceText();
    if(raw.size()>script::maxScriptBytes){status("Script exceeds 1 MB.");return;}
    auto plan=script::parse(raw,script::lines);
    if(!plan.error.empty()){status(plan.error);return;}
    auto config=translate::configuredRequest();
    if(config.key.empty()){status("Set a text provider API key in AI settings.");return;}
    cancelled=false;
    pending=raw;
    try{
        worker=std::async(std::launch::async,[this,raw=std::move(raw),config=std::move(config)]{
            return script::autoTag(raw,config,cancelled);
        });
    }catch(...){pending.clear();status("Could not start AI tagging.");return;}
    job=Job::tagging;
    status("Tagging dialogue…");
    refresh();
}

void Panel::startBatch(eleven::Request request,RunMode how){
    auto i=selection(Choice);
    if(i<0 || i>=int(voices.size())){start(Job::list);return;}
    request.voice=voiceId=voices[i].id;
    request.model=script::models[std::clamp(selection(Model),0,3)];
    request.speed=(7+selection(Speed))/10.;
    request.percent=int(SendMessage(item(Range),TBM_GETPOS,0,0));
    bool redo=how!=RunMode::normal;
    auto source=script::identify(audio.file);
    auto& saved=journal.get(audio.file);
    if(redo && (source.batch.empty() || saved.text.empty())){status("Select a recorded cue first.");return;}
    auto raw=how==RunMode::repeat?saved.text:voiceText();
    if(raw.size()>script::maxScriptBytes){status("Script exceeds 1 MB.");return;}
    auto grouping=how==RunMode::repeat?script::whole:script::Mode(selection(Grouping));
    auto plan=script::parse(raw,grouping);
    auto mapping=cast;
    if(!plan.error.empty()){status(plan.error);SetFocus(item(Input));return;}
    if(redo){
        if(how==RunMode::repeat){
            if(std::none_of(voices.begin(),voices.end(),[&](auto& v){return v.id==saved.voice;})){
                status("Saved voice unavailable. Choose a voice and regenerate from the editor.");return;
            }
            saved.apply(request);
            mapping=script::loadCast(saved.cast);
        }else{
            if(source.line>int(plan.cues.size())){status("That cue is missing from the editor.");return;}
            // Preserve the original timing and batch when replacing a single performance.
            auto cue=std::move(plan.cues[source.line-1]);
            plan=script::parse(cue.source,script::whole);
        }
        if(!plan.error.empty()){status(plan.error);return;}
        plan.cues.front().start=source.start;
        request.directory=audio.file.parent_path();
    }
    auto error=script::validate(plan,request,mapping,voices);
    if(!error.empty()){status(error);SetFocus(item(Input));return;}
    clearBatch();
    batch.cues=std::move(plan.cues);
    batch.versions=redo?1:std::clamp(selection(Versions)+1,1,5);
    batch.cast=std::move(mapping);
    batch.id=redo?source.batch:std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    if(redo){
        batch.lineOffset=source.line-1;
        batch.versionOffset=journal.nextVersion(audio.file)-1;
    }
    batchRequest=std::move(request);
    cancelled=false;
    queueNext();
}

void Panel::queueNext(){
    auto clip=batch.clip();
    try{
        worker=std::async(std::launch::async,[this,clip,req=batchRequest,
                cue=batch.cues.at(clip.line-1-batch.lineOffset),mapping=batch.cast](){
            return script::renderClip(req,cue,mapping,clip,cancelled,eleven::send);
        });
    }catch(...){
        clearBatch();
        status("Could not start the ElevenLabs request.");
        refresh();
        return;
    }
    job=Job::batch;
    status("Generating "+std::to_string(batch.next+1)+" / "+std::to_string(batch.total())+
           "   ·   Cue "+std::to_string(clip.line)+"   ·   V"+std::to_string(clip.version));
    refresh();
}

void Panel::finishVoice(Job mode,eleven::Result& result){
    if(mode==Job::tagging){
        if(!result.error.empty())status(result.error);
        else if(pending!=voiceText())status("Script edited. No tags applied.");
        else if(result.polished==pending)status("No new tags suggested.");
        else if(!result.polished.empty()){
            if(selection(Model)<2)select(Model,2);
            replaceScript(result.polished);
            status("");
        }
        pending.clear();
        refresh();
        return;
    }
    if(!result.file.empty()){
        auto clip=batch.clip();
        auto& cue=batch.cues.at(clip.line-1-batch.lineOffset);
        eleven::Recording info;
        info.batch=clip.batch;info.line=clip.line;info.version=clip.version;
        info.voice=batchRequest.voice;info.model=batchRequest.model;
        info.percent=batchRequest.percent;info.speed=batchRequest.speed;
        info.text=cue.source;
        script::Cast assigned;
        for(auto& turn:cue.turns)if(batch.cast.count(turn.role))assigned[turn.role]=batch.cast.at(turn.role);
        info.cast=script::saveCast(assigned);
        record(result.file,std::move(info),batch.versionOffset>0);
    }
    if(!result.error.empty() || result.file.empty()){
        auto clip=batch.clip();
        status("Cue "+std::to_string(clip.line)+" · V"+std::to_string(clip.version)+" — "+
               (result.error.empty()?"No audio returned.":result.error));
    }else if(++batch.next<batch.total()){
        queueNext();
        return;
    }else{
        if(!batch.versionOffset){
            if(batch.cues.front().start>=0)destination=7;
            else if(batch.cues.size()>1)destination=6;
            else if(destination>=3)destination=0;
            if(batch.cues.size()>1)choose(int(files.size())-1);
        }
        autoPreview();
        if(GetForegroundWindow()==window && GetFocus()==item(Generate))SetFocus(item(Play));
    }
    clearBatch();
    saveState();
    refresh();
}
