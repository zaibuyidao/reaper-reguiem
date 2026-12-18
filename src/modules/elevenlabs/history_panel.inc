// Shared host controls for the optional sound and voice generators.
void Panel::loadState(){
    auto resource=library().resource;
    auto path=resource/"Requiem"/"Data"/"ElevenLabs"/(voice()?"voice.json":"sound.json");
    if(!journal.load(resource.empty()?fs::path{}:path))message="Cannot open the local generation history.";
    catalog.clear();rows.clear();
    favoriteOnly=optionsOpen=insertMenu=false;
    restoreSelection=true;
    select(Candidates,journal.count-1);
    if(!journal.draft.empty())label(Input,journal.draft);
}

void Panel::saveState(){
    if(!ready)return;
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    if(voice())journal.draft=voiceText();
    else
#endif
    journal.draft=text(item(Input));
    journal.count=std::clamp(selection(Candidates)+1,1,5);
    if(!audio.file.empty())journal.last=audio.file;
    if(!journal.save())status("Could not save history preferences and draft.");
}

void Panel::rebuild(fs::path selected,bool keepMessage){
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    if(voice())for(auto& file:catalog){
        if(journal.records.count(file))continue;
        auto clip=script::identify(file);
        if(clip.batch.empty())continue;
        auto& old=journal.records[file];
        old.batch=clip.batch;old.line=clip.line;old.version=clip.version;
    }
#endif
    rows=journal.rows(catalog,voice(),favoriteOnly);
    files.clear();
    int found=-1;
    for(auto& row:rows){
        if(row.selected==selected || (voice() && journal.sameCue(row.selected,selected)))found=int(files.size());
        files.push_back(row.selected);
    }
    index=found>=0?found:int(files.size())-1;
    if(!keepMessage && job==Job::idle)message.clear();
    auto path=index>=0?files[index]:fs::path{};
    if(audio.file!=path && !audio.load(path) && index>=0)message="Cannot open the selected audio file.";
    int row=int(files.size())-1-index;
    viewport(index<0?0:row<first?row:row>=first+page?row-page+1:first);
    refresh();
}

void Panel::record(const fs::path& file,eleven::Recording entry,bool prefer){
    journal.records[file]=std::move(entry);
    if(prefer && voice())journal.pick(file);
    if(std::find(catalog.begin(),catalog.end(),file)==catalog.end())catalog.push_back(file);
    if(scanner.valid())rescan=true;
    restoreSelection=favoriteOnly=false;
    rebuild(file);
}

void Panel::toggleFavorite(int i){
    if(i<0 || i>=int(files.size()))return;
    auto& entry=journal.records[files[i]];
    entry.favorite=!entry.favorite;
    if(favoriteOnly && !entry.favorite)rebuild(audio.file);
    else invalidate(Wave);
}

void Panel::version(int row,int v,bool audition){
    if(row<0 || row>=int(rows.size()) || v<0 || v>=int(rows[row].versions.size()))return;
    auto path=rows[row].versions[v];
    journal.pick(path);
    rows[row].selected=files[row]=path;
    choose(row);
    if(audition && !audio.file.empty()){
        audio.pause();audio.seek(0);
        if(!audio.play())status("Could not start REAPER preview.");
        refresh();
    }
    SetFocus(item(Play));
}

void Panel::versionMenu(int i){
    if(i<0 || i>=int(rows.size()))return;
    std::vector<std::string> titles;
    int current=-1;
    for(auto& file:rows[i].versions){
        if(file==files[i])current=int(titles.size());
        auto& rec=journal.get(file);
        titles.push_back("V"+std::to_string(rec.version)+(rec.favorite?"    ★":""));
    }
    menuOpen=true;
    int v=popup(window,nullptr,titles,current);
    menuOpen=false;
    if(window && v>=0)version(i,v);
}

void Panel::useSettings(){
    if(!canRepeat() || job!=Job::idle)return;
    auto& r=journal.get(audio.file);
    SendMessage(item(Range),TBM_SETPOS,TRUE,r.percent);
    if(voice()){
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
        auto clip=script::identify(audio.file);
        for(int i=0;i<int(std::size(script::models));++i)if(script::models[i]==r.model)select(Model,i);
        for(int i=0;i<int(voices.size());++i)if(voices[i].id==r.voice)select(Choice,i);
        select(Speed,std::clamp(int(std::round(r.speed*10))-7,0,5));
        auto roles=script::loadCast(r.cast);
        for(auto& role:script::parse(r.text,script::whole).roles){
            if(roles.count(role))cast[role]=roles.at(role);
            else cast.erase(role);
        }
        select(Grouping,clip.start>=0?script::lines:script::whole);
        replaceScript((clip.start>=0?script::timestamp(clip.start)+" ":"")+r.text);
#endif
    }else{
        label(Input,r.original.empty()?r.text:r.original);
        select(Choice,0);
        if(r.seconds>=.5){
            int i=customDuration;
            for(int k=2;k<customDuration;++k)if(lengths[k]==r.seconds)i=k;
            select(Choice,i);
            if(i==customDuration){
                char buf[32]{};snprintf(buf,sizeof(buf),"%.3f",r.seconds);
                label(Custom,buf);
            }
        }
        CheckDlgButton(window,Loop,r.loop?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(window,Polish,r.polish?BST_CHECKED:BST_UNCHECKED);
    }
    updatePercent();layout();status("");SetFocus(item(Input));
}

void Panel::labelGenerate(){
    int n=selection(Candidates)+1;
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
    if(voice())n=requestCount;
#endif
    generateText=job!=Job::idle?"Stop":voice() && voices.empty()?"Load voices":
                 n>1?"Generate × "+std::to_string(n):"Generate";
    label(Generate,generateText);
    EnableWindow(item(GenerateOptions),job==Job::idle);
    invalidate(Generate);invalidate(GenerateOptions);
}

void Panel::showMenu(HWND anchor,const std::vector<Entry>& entries){
    auto menu=CreatePopupMenu();
    if(!menu)return;
    int id=0;
    for(auto& item:entries){
        ++id;
        int flags=item.title.empty()?MF_SEPARATOR:MF_STRING|(item.checked?MF_CHECKED:0);
#ifdef _WIN32
        AppendMenuW(menu,flags,id,audition::decode(item.title.c_str()).c_str());
#else
        InsertMenu(menu,GetMenuItemCount(menu),MF_BYPOSITION|flags,id,item.title.c_str());
#endif
    }
    POINT pt{};
    int flags=TPM_RETURNCMD|TPM_NONOTIFY;
    if(anchor){
        RECT rect{};GetWindowRect(anchor,&rect);
        bool generate=anchor==item(GenerateOptions);
        pt={generate?rect.right:rect.left,generate?rect.bottom+2:rect.top-2};
        flags|=generate?TPM_RIGHTALIGN:TPM_BOTTOMALIGN;
    }else GetCursorPos(&pt);
    menuOpen=true;
    int command=TrackPopupMenu(menu,flags,pt.x,pt.y,0,window,nullptr);
    DestroyMenu(menu);
    menuOpen=false;
    if(window && command>0 && command<=int(entries.size()))runAction(entries[command-1].action);
}

void Panel::generationMenu(){
    if(job!=Job::idle)return;
    using A=MenuAction;
    std::vector<Entry> list{{A::generate,voice()?"Generate script":"Generate from editor"}};
    if(canRepeat()){
        list.push_back({A::repeat,voice()?"Regenerate selected cue":"Regenerate this sound"});
        if(voice())list.push_back({A::edited,"Regenerate cue "+std::to_string(journal.get(audio.file).line)+" from edited script"});
        list.push_back({A::reuse,voice()?"Load cue and settings":"Load description and settings"});
    }
    list.push_back({A::generate,""});
    list.push_back({A::autoplay,"Auto-preview after generation",journal.autoplay});
    if(voice())list.push_back({A::refresh,"Refresh voices"});
    optionsOpen=true;invalidate(GenerateOptions);
#ifdef _WIN32
    UpdateWindow(item(GenerateOptions));
#endif
    showMenu(item(GenerateOptions),list);
    optionsOpen=false;
    if(window)invalidate(GenerateOptions);
}

void Panel::historyMenu(bool context){
    using A=MenuAction;
    std::vector<Entry> list;
    if(!audio.file.empty()){
        list.push_back({A::favorite,"Favorite this version",journal.get(audio.file).favorite});
        if(index>=0 && rows[index].versions.size()>1)list.push_back({A::versions,"Choose version…"});
        if(job==Job::idle && canRepeat()){
            list.push_back({A::repeat,voice()?"Regenerate this cue":"Regenerate this sound"});
            if(voice())list.push_back({A::edited,"Regenerate cue "+std::to_string(journal.get(audio.file).line)+" from edited script"});
            list.push_back({A::reuse,voice()?"Load cue and settings":"Load description and settings"});
        }
        list.push_back({A::open,""});
        list.push_back({A::locate,"Show file in Media Explorer"});
        list.push_back({A::copy,"Copy file path"});
        list.push_back({A::save,"Save as…"});
        if(job==Job::idle)list.push_back({A::insert,targets[destination]});
        list.push_back({A::remove,"Remove version from history"});
        list.push_back({A::open,""});
    }
    list.push_back({A::filter,"Favorites only",favoriteOnly});
    list.push_back({A::open,"Open output folder in Media Explorer"});
    list.push_back({A::scan,"Refresh history"});
    if(std::any_of(journal.records.begin(),journal.records.end(),[](auto& pair){return pair.second.removed;}))
        list.push_back({A::restore,"Restore removed versions"});
    showMenu(context?nullptr:item(History),list);
}

void Panel::runAction(MenuAction command){
    using A=MenuAction;
    switch(command){
        case A::open:if(auto error=browse(directory(),true))status(error);break;
        case A::scan:scan();break;
        case A::locate:action(Folder);break;
        case A::save:action(Save);break;
        case A::copy:ui::copyText(window,audio.file.u8string());break;
        case A::insert:action(Insert);break;
        case A::versions:versionMenu(index);break;
        case A::generate:start(Job::audio);break;
        case A::repeat:start(Job::audio,RunMode::repeat);break;
        case A::edited:start(Job::audio,RunMode::edited);break;
        case A::refresh:start(Job::list);break;
        case A::reuse:useSettings();break;
        case A::favorite:toggleFavorite(index);break;
        case A::filter:favoriteOnly=!favoriteOnly;rebuild(audio.file);break;
        case A::autoplay:journal.autoplay=!journal.autoplay;break;
        case A::remove:
            if(!audio.file.empty()){
                journal.records[audio.file].removed=true;
                rebuild(audio.file);
            }
            break;
        case A::restore:
            for(auto& pair:journal.records)pair.second.removed=false;
            favoriteOnly=false;
            rebuild(audio.file);
            break;
    }
}

void Panel::autoPreview(){
    if(journal.autoplay && !audio.file.empty()){
        audio.pause();audio.seek(0);
        if(!audio.play())status("Could not start REAPER preview.");
    }
    refresh();
}

void Panel::queueSound(){
    queueJob(Job::audio,soundRequest);
    if(job==Job::audio && soundRemaining>1)
        status("Generating sound "+std::to_string(soundRecord.version)+" / "+
               std::to_string(soundRecord.version+soundRemaining-1));
}

void Panel::finishSound(eleven::Result& result){
    bool unchanged=!pending.empty() && pending==text(item(Input));
    if(!result.polished.empty()){
        if(unchanged){label(Input,result.polished);pending=result.polished;}
        // One text-provider call per set. All candidates use the same final prompt.
        soundRequest.text=soundRecord.text=result.polished;
        soundRequest.polish.reset();
    }
    if(!result.file.empty())record(result.file,soundRecord,false);
    if(result.error.empty() && !result.file.empty() && --soundRemaining>0){
        ++soundRecord.version;
        queueSound();return;
    }
    soundRequest={};soundRemaining=0;pending.clear();
    saveState();
    if(!result.error.empty())status(result.error);
    else{
        autoPreview();
        if(GetForegroundWindow()==window && unchanged &&
           (GetFocus()==item(Generate) || GetFocus()==item(Input)))SetFocus(item(Play));
    }
}
